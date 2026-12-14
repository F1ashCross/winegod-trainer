#include "dll/object_scan.h"

#include <Windows.h>

#include <algorithm>
#include <cstdint>
#include <vector>

#include "common/offsets.h"

namespace winegod::scan {
namespace {

// Every read is guarded: a torn pointer during GC / level streaming must never
// take the game down.
bool SafeReadQword(uintptr_t addr, uintptr_t& out) {
    __try {
        out = *reinterpret_cast<const uintptr_t*>(addr);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeReadU32(uintptr_t addr, uint32_t& out) {
    __try {
        out = *reinterpret_cast<const uint32_t*>(addr);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeReadI32(uintptr_t addr, int32_t& out) {
    __try {
        out = *reinterpret_cast<const int32_t*>(addr);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeReadF64(uintptr_t addr, double& out) {
    __try {
        out = *reinterpret_cast<const double*>(addr);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool PlausibleUserPtr(uintptr_t p) {
    return p >= 0x10000ull && p <= 0x00007FFFFFFFFFFFull && (p & 1) == 0;
}

// Walks UStruct::SuperStruct so blueprint subclasses match their C++ base.
bool DerivesFrom(uintptr_t cls, uintptr_t baseCls) {
    uintptr_t walk = cls;
    for (int depth = 0; depth < 24 && walk; ++depth) {
        if (walk == baseCls) {
            return true;
        }
        uintptr_t super = 0;
        if (!SafeReadQword(walk + offsets::ue::kUStructSuperStructOffset, super)) {
            return false;
        }
        if (super == walk) {
            return false;
        }
        walk = super;
    }
    return false;
}

} // namespace

void ScanGlasses(uintptr_t moduleBase, std::vector<GlassInfo>& out) {
    out.clear();
    if (!moduleBase) {
        return;
    }

    uintptr_t glassClass = 0;
    uintptr_t handlerClass = 0;
    if (!SafeReadQword(moduleBase + offsets::kRvaClassGlass, glassClass) || !glassClass) {
        return;
    }
    SafeReadQword(moduleBase + offsets::kRvaClassGlassPlacementHandler, handlerClass);

    uintptr_t chunkTable = 0;
    uint32_t  num        = 0;
    if (!SafeReadQword(moduleBase + offsets::kRvaGUObjectArrayObjects, chunkTable) || !chunkTable) {
        return;
    }
    if (!SafeReadU32(moduleBase + offsets::kRvaGUObjectArrayNumElements, num) || num == 0) {
        return;
    }
    if (num > 2000000u) {
        return;
    }

    std::vector<uintptr_t> handlers;
    handlers.reserve(8);

    const int32_t perChunk = offsets::ue::kElementsPerChunk;
    const uint32_t chunks  = (num + perChunk - 1) / perChunk;
    for (uint32_t c = 0; c < chunks; ++c) {
        uintptr_t chunkPtr = 0;
        if (!SafeReadQword(chunkTable + c * 8, chunkPtr) || chunkPtr == 0) {
            continue;
        }
        const uint32_t first = c * perChunk;
        const uint32_t count = (num - first) < static_cast<uint32_t>(perChunk)
                                   ? (num - first)
                                   : static_cast<uint32_t>(perChunk);
        for (uint32_t i = 0; i < count; ++i) {
            const uintptr_t item = chunkPtr + i * offsets::ue::kFUObjectItemSize;
            uintptr_t flags = 0;
            if (!SafeReadQword(item + offsets::ue::kFUObjectItemFlagsOffset, flags)) {
                continue;
            }
            if ((flags >> 32) & offsets::ue::kInternalFlagsDeadMask) {
                continue;
            }
            uintptr_t obj = 0;
            if (!SafeReadQword(item + offsets::ue::kFUObjectItemObjectOffset, obj) || obj == 0) {
                continue;
            }
            uintptr_t cls = 0;
            if (!SafeReadQword(obj + offsets::ue::kUObjectClassOffset, cls) || cls == 0) {
                continue;
            }

            if (handlerClass && handlers.size() < handlers.capacity()
                && DerivesFrom(cls, handlerClass)) {
                handlers.push_back(obj);
                continue;
            }

            if (!DerivesFrom(cls, glassClass)) {
                continue;
            }

            uint32_t objFlags = 0;
            if (SafeReadU32(obj + offsets::ue::kUObjectFlagsOffset, objFlags)) {
                if (objFlags & offsets::ue::kObjectFlagsSkipMask) {
                    continue; // CDO / archetype
                }
            }

            uintptr_t drinkData = 0;
            if (!SafeReadQword(obj + offsets::glass::kDrinkDataAssetPtr, drinkData)
                || !PlausibleUserPtr(drinkData)) {
                continue; // spawned cup that does not hold a drink yet
            }

            GlassInfo info{};
            info.glass     = reinterpret_cast<void*>(obj);
            info.drinkData = reinterpret_cast<void*>(drinkData);
            info.slotIndex = -1;
            SafeReadI32(drinkData + offsets::drink_data::kProof, info.proof);
            SafeReadI32(drinkData + offsets::drink_data::kScore, info.score);
            SafeReadI32(drinkData + offsets::drink_data::kKindB, info.kindB);
            SafeReadI32(drinkData + offsets::drink_data::kAmount, info.amount);
            if (info.proof < -1000 || info.proof > 1000) {
                continue;
            }

            // Placement coordinate: the row axis is the only component that changes
            // between cups standing on the same board.
            uintptr_t rootComp = 0;
            if (SafeReadQword(obj + offsets::glass::kRootComponent, rootComp)
                && PlausibleUserPtr(rootComp)) {
                double lateral = 0.0;
                double height  = 0.0;
                if (SafeReadF64(rootComp + offsets::glass::kLateralCoord, lateral)
                    && SafeReadF64(rootComp + offsets::glass::kHeightCoord, height)
                    && lateral > -10000.0 && lateral < 10000.0
                    && height > -100000.0 && height < 100000.0) {
                    info.lateral    = lateral;
                    info.height     = height;
                    info.hasLateral = true;
                }
            }
            out.push_back(info);
        }
    }

    // The placement handler's array is NOT the on-screen order (verified live:
    // array slots 0/1/2 carried lateral 0 / +26 / -26, i.e. middle, one side,
    // the other side). Keep its index only as a tiebreaker/diagnostic.
    int32_t bestMatches = 0;
    for (uintptr_t hobj : handlers) {
        uintptr_t arrPtr = 0;
        uint32_t  arrNum = 0;
        if (!SafeReadQword(hobj + offsets::glass_placement::kGlassesArray, arrPtr)
            || !PlausibleUserPtr(arrPtr)) {
            continue;
        }
        if (!SafeReadU32(hobj + offsets::glass_placement::kGlassesArray + 8, arrNum)) {
            continue;
        }
        if (arrNum == 0 || arrNum > 16) {
            continue;
        }
        int32_t matches = 0;
        int32_t slotOf[16]{};
        for (uint32_t k = 0; k < arrNum; ++k) {
            slotOf[k] = -1;
            uintptr_t elem = 0;
            if (!SafeReadQword(arrPtr + k * 8, elem) || elem == 0) {
                continue;
            }
            for (size_t idx = 0; idx < out.size(); ++idx) {
                if (reinterpret_cast<uintptr_t>(out[idx].glass) == elem) {
                    slotOf[k] = static_cast<int32_t>(idx);
                    ++matches;
                    break;
                }
            }
        }
        if (matches > bestMatches) {
            bestMatches = matches;
            for (uint32_t k = 0; k < arrNum; ++k) {
                if (slotOf[k] >= 0) {
                    out[static_cast<size_t>(slotOf[k])].slotIndex = static_cast<int32_t>(k);
                }
            }
        }
    }

    // Row order == the lateral coordinate. This keeps the middle cup in the middle
    // even while the cups get shuffled between 查验 and 喝.
    std::stable_sort(out.begin(), out.end(),
                     [](const GlassInfo& a, const GlassInfo& b) {
                         if (a.hasLateral != b.hasLateral) {
                             return a.hasLateral; // located cups first
                         }
                         if (a.hasLateral && b.hasLateral) {
                             const double d = a.lateral - b.lateral;
                             if (d != 0.0) {
                                 return d < 0.0;
                             }
                         }
                         return a.slotIndex < b.slotIndex;
                     });
}

} // namespace winegod::scan
