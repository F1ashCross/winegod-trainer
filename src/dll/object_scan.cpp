#include "dll/object_scan.h"

#include <Windows.h>

#include <algorithm>
#include <cstdint>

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

bool PlausibleUserPtr(uintptr_t p) {
    return p >= 0x10000ull && p <= 0x00007FFFFFFFFFFFull && (p & 1) == 0;
}

} // namespace

void ScanGlasses(uintptr_t moduleBase, std::vector<GlassInfo>& out) {
    out.clear();
    if (!moduleBase) {
        return;
    }

    uintptr_t glassClass = 0;
    if (!SafeReadQword(moduleBase + offsets::kRvaClassGlass, glassClass) || !glassClass) {
        return;
    }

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

    const int32_t perChunk = offsets::ue::kElementsPerChunk;
    const uint32_t chunks  = (num + perChunk - 1) / perChunk;
    int32_t slot = 0;
    for (uint32_t c = 0; c < chunks; ++c) {
        uintptr_t chunkPtr = 0;
        if (!SafeReadQword(chunkTable + c * 8, chunkPtr) || chunkPtr == 0) {
            continue;
        }
        const uint32_t first = c * perChunk;
        const uint32_t count = (num - first) < static_cast<uint32_t>(perChunk)
                                   ? (num - first)
                                   : static_cast<uint32_t>(perChunk);
        for (uint32_t i = 0; i < count; ++i, ++slot) {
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
            // Cups are blueprint subclasses, so walk the SuperStruct chain.
            bool isGlass = false;
            uintptr_t walk = cls;
            for (int depth = 0; depth < 24 && walk; ++depth) {
                if (walk == glassClass) {
                    isGlass = true;
                    break;
                }
                uintptr_t super = 0;
                if (!SafeReadQword(walk + offsets::ue::kUStructSuperStructOffset, super)) {
                    break;
                }
                walk = super;
            }
            if (!isGlass) {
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
            info.order     = slot;
            SafeReadI32(drinkData + offsets::drink_data::kProof, info.proof);
            SafeReadI32(drinkData + offsets::drink_data::kScore, info.score);
            SafeReadI32(drinkData + offsets::drink_data::kKindB, info.kindB);
            SafeReadI32(drinkData + offsets::drink_data::kAmount, info.amount);
            if (info.proof < -1000 || info.proof > 1000) {
                continue;
            }
            out.push_back(info);
        }
    }

    std::stable_sort(out.begin(), out.end(),
                     [](const GlassInfo& a, const GlassInfo& b) { return a.order < b.order; });
}

} // namespace winegod::scan
