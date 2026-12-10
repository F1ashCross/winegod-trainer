#pragma once

#include <Windows.h>
#include <cstdint>
#include <cstring>
#include <cwchar>

#include "offsets.h"

namespace winegod::ue5 {

struct BuildInfo {
    uintptr_t moduleBase = 0;
    uint32_t  timeDateStamp = 0;
    uint32_t  sizeOfImage = 0;
    bool      moduleNameOk = false;
    bool      fingerprintOk = false;
};

inline bool IsCanonicalUserPtr(const void* p) noexcept {
    const auto v = reinterpret_cast<uintptr_t>(p);
    return v >= 0x10000ull && v <= 0x00007FFFFFFFFFFFull && (v & 0x7ull) == 0;
}

inline BuildInfo ValidateMainModule() noexcept {
    BuildInfo info{};
    HMODULE hMod = GetModuleHandleW(nullptr);
    if (!hMod) {
        return info;
    }
    info.moduleBase = reinterpret_cast<uintptr_t>(hMod);

    wchar_t path[MAX_PATH]{};
    DWORD len = GetModuleFileNameW(hMod, path, MAX_PATH);
    if (len > 0 && len < MAX_PATH) {
        const wchar_t* baseName = wcsrchr(path, L'\\');
        baseName = baseName ? (baseName + 1) : path;
        info.moduleNameOk = (_wcsicmp(baseName, offsets::kTargetExeName) == 0);
    }

    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(info.moduleBase);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) {
        return info;
    }
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(info.moduleBase + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) {
        return info;
    }

    info.timeDateStamp = nt->FileHeader.TimeDateStamp;
    info.sizeOfImage   = nt->OptionalHeader.SizeOfImage;
    info.fingerprintOk = info.moduleNameOk &&
                         (info.timeDateStamp == offsets::kExpectedTimeDateStamp) &&
                         (info.sizeOfImage == offsets::kExpectedSizeOfImage);
    return info;
}

inline void* ReadPtr(uintptr_t addr) noexcept {
    if (!IsCanonicalUserPtr(reinterpret_cast<const void*>(addr))) {
        return nullptr;
    }
    return *reinterpret_cast<void* const*>(addr);
}

inline int32_t ReadI32(uintptr_t addr) noexcept {
    return *reinterpret_cast<const int32_t*>(addr);
}

inline uint32_t ReadU32(uintptr_t addr) noexcept {
    return *reinterpret_cast<const uint32_t*>(addr);
}

inline void WriteI32(uintptr_t addr, int32_t val) noexcept {
    *reinterpret_cast<int32_t*>(addr) = val;
}

inline void WriteF32(uintptr_t addr, float val) noexcept {
    *reinterpret_cast<float*>(addr) = val;
}

inline bool IsUClassChildOf(const void* objClass, const void* targetClass) noexcept {
    if (!IsCanonicalUserPtr(objClass) || !IsCanonicalUserPtr(targetClass)) {
        return false;
    }
    if (objClass == targetClass) {
        return true;
    }
    const auto objC = reinterpret_cast<uintptr_t>(objClass);
    const auto tgtC = reinterpret_cast<uintptr_t>(targetClass);

    const int32_t targetIdx = ReadI32(tgtC + offsets::ue::kStructBaseChainCountOffset);
    const int32_t objIdx    = ReadI32(objC + offsets::ue::kStructBaseChainCountOffset);
    if (targetIdx < 0 || targetIdx > 64 || targetIdx > objIdx) {
        return false;
    }

    const auto* chainArray = *reinterpret_cast<const uintptr_t* const*>(
        objC + offsets::ue::kStructBaseChainArrayOffset);
    if (!IsCanonicalUserPtr(chainArray)) {
        return false;
    }
    return chainArray[targetIdx] == (tgtC + offsets::ue::kStructBaseChainArrayOffset);
}

inline bool IsObjectA(const void* obj, const void* targetClass) noexcept {
    if (!IsCanonicalUserPtr(obj) || !IsCanonicalUserPtr(targetClass)) {
        return false;
    }
    const void* cls = ReadPtr(reinterpret_cast<uintptr_t>(obj) + offsets::ue::kUObjectClassOffset);
    return IsUClassChildOf(cls, targetClass);
}

inline bool IsObjectAliveInArray(uintptr_t base, const void* obj) noexcept {
    if (!IsCanonicalUserPtr(obj)) {
        return false;
    }
    const auto objAddr = reinterpret_cast<uintptr_t>(obj);
    const uint32_t objFlags = ReadU32(objAddr + offsets::ue::kUObjectFlagsOffset);
    if ((objFlags & offsets::ue::kObjectFlagsSkipMask) != 0) {
        return false;
    }

    const int32_t internalIndex = ReadI32(objAddr + offsets::ue::kUObjectInternalIndexOffset);
    const int32_t numElements   = ReadI32(base + offsets::kRvaGUObjectArrayNumElements);
    if (internalIndex < 0 || internalIndex >= numElements || numElements > 4 * 1024 * 1024) {
        return false;
    }

    const auto* chunks = *reinterpret_cast<const uintptr_t* const*>(
        base + offsets::kRvaGUObjectArrayObjects);
    if (!IsCanonicalUserPtr(chunks)) {
        return false;
    }

    const int32_t chunkIdx = internalIndex / offsets::ue::kElementsPerChunk;
    const int32_t itemIdx  = internalIndex % offsets::ue::kElementsPerChunk;
    const uintptr_t chunk  = chunks[chunkIdx];
    if (!IsCanonicalUserPtr(reinterpret_cast<const void*>(chunk))) {
        return false;
    }

    const uintptr_t itemAddr = chunk + static_cast<size_t>(itemIdx) * offsets::ue::kFUObjectItemSize;
    const int64_t refFlags   = *reinterpret_cast<const int64_t*>(itemAddr + offsets::ue::kFUObjectItemFlagsOffset);
    const uint32_t intFlags  = static_cast<uint32_t>(refFlags >> 32);
    if ((intFlags & offsets::ue::kInternalFlagsDeadMask) != 0) {
        return false;
    }
    const void* arrayObj = *reinterpret_cast<void* const*>(itemAddr + offsets::ue::kFUObjectItemObjectOffset);
    return arrayObj == obj;
}

struct BacchusHandles {
    void* playerProgressSubsystem = nullptr;
    void* mainGameSubsystem       = nullptr;
    void* activePlayerDrinker     = nullptr;
    void* activeBartenderDrinker  = nullptr;
    void* playerStatusComponent   = nullptr;
    void* bossStatusComponent     = nullptr;
};

// Must be called on the UE5 Game Thread.
inline BacchusHandles ResolveBacchusHandles(uintptr_t base) noexcept {
    BacchusHandles out{};
    if (!base) {
        return out;
    }

    const void* clsProgress  = ReadPtr(base + offsets::kRvaClassPlayerProgressSubsystem);
    const void* clsMainGame  = ReadPtr(base + offsets::kRvaClassMainGameSubsystem);
    const void* clsDrkStatus = ReadPtr(base + offsets::kRvaClassDrinkerStatusComponent);
    const void* clsPlayer    = ReadPtr(base + offsets::kRvaClassDrinkerPlayer);
    const void* clsBartender = ReadPtr(base + offsets::kRvaClassDrinkerBartender);

    const int32_t numElements = ReadI32(base + offsets::kRvaGUObjectArrayNumElements);
    if (numElements <= 0 || numElements > 4 * 1024 * 1024) {
        return out;
    }
    const auto* chunks = *reinterpret_cast<const uintptr_t* const*>(
        base + offsets::kRvaGUObjectArrayObjects);
    if (!IsCanonicalUserPtr(chunks)) {
        return out;
    }

    // Pass 1: find UBCS_PlayerProgressSubsystem and UBCS_MainGameSubsystem.
    const int32_t numChunks = (numElements + offsets::ue::kElementsPerChunk - 1) / offsets::ue::kElementsPerChunk;
    for (int32_t c = 0; c < numChunks; ++c) {
        const uintptr_t chunk = chunks[c];
        if (!IsCanonicalUserPtr(reinterpret_cast<const void*>(chunk))) {
            continue;
        }
        const int32_t countInChunk = (c == numChunks - 1)
            ? (numElements - c * offsets::ue::kElementsPerChunk)
            : offsets::ue::kElementsPerChunk;

        for (int32_t i = 0; i < countInChunk; ++i) {
            const uintptr_t itemAddr = chunk + static_cast<size_t>(i) * offsets::ue::kFUObjectItemSize;
            const int64_t refFlags   = *reinterpret_cast<const int64_t*>(itemAddr + offsets::ue::kFUObjectItemFlagsOffset);
            if (((static_cast<uint32_t>(refFlags >> 32)) & offsets::ue::kInternalFlagsDeadMask) != 0) {
                continue;
            }
            void* obj = *reinterpret_cast<void* const*>(itemAddr + offsets::ue::kFUObjectItemObjectOffset);
            if (!IsCanonicalUserPtr(obj)) {
                continue;
            }
            const auto objAddr = reinterpret_cast<uintptr_t>(obj);
            if ((ReadU32(objAddr + offsets::ue::kUObjectFlagsOffset) & offsets::ue::kObjectFlagsSkipMask) != 0) {
                continue;
            }
            const void* objClass = ReadPtr(objAddr + offsets::ue::kUObjectClassOffset);

            if (clsProgress && objClass == clsProgress) {
                out.playerProgressSubsystem = obj;
            } else if (clsMainGame && objClass == clsMainGame) {
                void* pDrinker = ReadPtr(objAddr + offsets::main_game::kPlayerDrinkerPtr);
                void* bDrinker = ReadPtr(objAddr + offsets::main_game::kBartenderDrinkerPtr);
                const bool pAlive = IsObjectAliveInArray(base, pDrinker);
                const bool bAlive = IsObjectAliveInArray(base, bDrinker);
                if (!out.mainGameSubsystem || pAlive || bAlive) {
                    out.mainGameSubsystem = obj;
                    if (pAlive) out.activePlayerDrinker = pDrinker;
                    if (bAlive) out.activeBartenderDrinker = bDrinker;
                }
            }
        }
    }

    // Pass 2: match live UBCS_DrinkerStatusComponent instances to Player and Boss (Bartender).
    if (!clsDrkStatus) {
        return out;
    }

    void* fallbackPlayerComp = nullptr;
    void* fallbackBossComp   = nullptr;

    for (int32_t c = 0; c < numChunks; ++c) {
        const uintptr_t chunk = chunks[c];
        if (!IsCanonicalUserPtr(reinterpret_cast<const void*>(chunk))) {
            continue;
        }
        const int32_t countInChunk = (c == numChunks - 1)
            ? (numElements - c * offsets::ue::kElementsPerChunk)
            : offsets::ue::kElementsPerChunk;

        for (int32_t i = 0; i < countInChunk; ++i) {
            const uintptr_t itemAddr = chunk + static_cast<size_t>(i) * offsets::ue::kFUObjectItemSize;
            const int64_t refFlags   = *reinterpret_cast<const int64_t*>(itemAddr + offsets::ue::kFUObjectItemFlagsOffset);
            if (((static_cast<uint32_t>(refFlags >> 32)) & offsets::ue::kInternalFlagsDeadMask) != 0) {
                continue;
            }
            void* obj = *reinterpret_cast<void* const*>(itemAddr + offsets::ue::kFUObjectItemObjectOffset);
            if (!IsCanonicalUserPtr(obj)) {
                continue;
            }
            const auto objAddr = reinterpret_cast<uintptr_t>(obj);
            if ((ReadU32(objAddr + offsets::ue::kUObjectFlagsOffset) & offsets::ue::kObjectFlagsSkipMask) != 0) {
                continue;
            }
            const void* objClass = ReadPtr(objAddr + offsets::ue::kUObjectClassOffset);
            if (!IsUClassChildOf(objClass, clsDrkStatus)) {
                continue;
            }

            void* owner = ReadPtr(objAddr + offsets::drinker_status::kOwnerActorPtr);
            if (!IsObjectAliveInArray(base, owner)) {
                continue;
            }

            if (out.activePlayerDrinker && owner == out.activePlayerDrinker) {
                out.playerStatusComponent = obj;
            } else if (out.activeBartenderDrinker && owner == out.activeBartenderDrinker) {
                out.bossStatusComponent = obj;
            } else {
                if (clsPlayer && IsObjectA(owner, clsPlayer)) {
                    fallbackPlayerComp = obj;
                } else if (clsBartender && IsObjectA(owner, clsBartender)) {
                    fallbackBossComp = obj;
                }
            }
        }
    }

    if (!out.playerStatusComponent) {
        out.playerStatusComponent = fallbackPlayerComp;
    }
    if (!out.bossStatusComponent) {
        out.bossStatusComponent = fallbackBossComp;
    }
    return out;
}

} // namespace winegod::ue5
