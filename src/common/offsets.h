#pragma once

#include <cstdint>
#include <cstddef>

namespace winegod::offsets {

// Verified against game binary:
//   PUKEY_GODDESS_SHOT_TRICK\Binaries\Win64\PUKEY_GODDESS_SHOT_TRICK-Win64-Shipping.exe
//   ProductVersion / FileVersion : ++UE5+Release-5.8-CL-58902052 (5.8.4.0)
//   PE TimeDateStamp             : 0x231E6451
//   PE SizeOfImage               : 0x093D9000
//   PE CheckSum                  : 0x0905DD86
// All addresses below are RVAs relative to the main executable module base.

inline constexpr wchar_t kTargetExeName[] = L"PUKEY_GODDESS_SHOT_TRICK-Win64-Shipping.exe";
inline constexpr uint32_t kExpectedTimeDateStamp = 0x231E6451u;
inline constexpr uint32_t kExpectedSizeOfImage   = 0x093D9000u;

// --- UE 5.8 Core Globals (RVAs verified from FWeakObjectPtr::Get @ RVA 0x1503B20) ---
inline constexpr uintptr_t kRvaGUObjectArrayObjects     = 0x08916980; // FUObjectItem**
inline constexpr uintptr_t kRvaGUObjectArrayNumElements = 0x08916988; // int32_t

// --- UE 5.8 Core Functions (RVAs verified from Bacchus disassembly) ---
inline constexpr uintptr_t kRvaWeakObjectPtrGet        = 0x01503B20; // UObject* (const FWeakObjectPtr*)
inline constexpr uintptr_t kRvaProcessMulticastDelegate = 0x02301F30; // void (const void* delegate, void* params)

// --- /Script/Bacchus Cached StaticClass UClass* Globals (RVAs verified from StaticClass thunks) ---
inline constexpr uintptr_t kRvaClassDrinkerStatusComponent = 0x08AF7458; // UBCS_DrinkerStatusComponent::StaticClass()
inline constexpr uintptr_t kRvaClassDrinker                = 0x08AF7608; // ABCS_Drinker::StaticClass()
inline constexpr uintptr_t kRvaClassDrinkerBartender       = 0x08AF7A88; // ABCS_Drinker_Bartender::StaticClass()
inline constexpr uintptr_t kRvaClassDrinkerPlayer          = 0x08AF7C20; // ABCS_Drinker_Player::StaticClass()
inline constexpr uintptr_t kRvaClassMainGameSubsystem      = 0x08AF8D40; // UBCS_MainGameSubsystem::StaticClass()
inline constexpr uintptr_t kRvaClassPlayerProgressSubsystem = 0x08AF91A8; // UBCS_PlayerProgressSubsystem::StaticClass()

// --- /Script/Bacchus Native Functions (RVAs verified from exec* thunks & disassembly) ---
// UBCS_PlayerProgressSubsystem::GetAlcoholMax(this) -> int32_t (clamps to [0, MaxAlcoholMax])
inline constexpr uintptr_t kRvaPlayerProgressGetAlcoholMax = 0x04E04D00;
// UBCS_PlayerProgressSubsystem::RefreshEffectiveAlcoholMax(this) -> void
inline constexpr uintptr_t kRvaPlayerProgressRefreshAlcoholMax = 0x04E08BD0;
// UBCS_PlayerProgressSubsystem::SetCoin(this, int32_t NewCoin) -> void (sets bNotify=1, jumps to SetCoinInternal)
inline constexpr uintptr_t kRvaPlayerProgressSetCoin = 0x04E0F690;
// UBCS_PlayerProgressSubsystem::SetCoinInternal(this, int32_t NewCoin, bool bNotify) -> void
inline constexpr uintptr_t kRvaPlayerProgressSetCoinInternal = 0x04E0F6A0;

// UBCS_DrinkerStatusComponent::SetAlcoholMax(this, int32_t NewMax) -> void (clamps < 0 to 0)
inline constexpr uintptr_t kRvaDrinkerStatusSetAlcoholMax = 0x04DA8AC0;
// UBCS_DrinkerStatusComponent::SetCurrentAlcohol(this, int32_t NewAlcohol, bool bUpdatePrev) -> void
inline constexpr uintptr_t kRvaDrinkerStatusSetCurrentAlcohol = 0x04DA8B30;

// --- Verified Struct Layouts (offsets in bytes) ---
namespace ue {
    inline constexpr size_t kUObjectFlagsOffset         = 0x08; // uint32_t EObjectFlags
    inline constexpr size_t kUObjectInternalIndexOffset = 0x0C; // int32_t
    inline constexpr size_t kUObjectClassOffset         = 0x10; // UClass*

    inline constexpr size_t kStructBaseChainArrayOffset = 0x30; // FStructBaseChain**
    inline constexpr size_t kStructBaseChainCountOffset = 0x38; // int32_t NumStructBasesInChainMinusOne

    inline constexpr size_t kFUObjectItemSize           = 0x18;
    inline constexpr size_t kFUObjectItemFlagsOffset    = 0x00; // int64_t; (val >> 32) & 0x10200000 = Garbage|Unreachable
    inline constexpr size_t kFUObjectItemObjectOffset   = 0x08; // UObject*
    inline constexpr uint32_t kInternalFlagsDeadMask    = 0x10200000u;
    inline constexpr uint32_t kObjectFlagsSkipMask      = 0x00000010u | 0x00000020u; // RF_ClassDefaultObject | RF_ArchetypeObject
    inline constexpr int32_t  kElementsPerChunk         = 65536;
}

namespace player_progress {
    inline constexpr size_t kOnCoinChangedDelegate      = 0x0040;
    inline constexpr size_t kOnAlcoholMaxChangedDelegate = 0x00A0;
    inline constexpr size_t kCachedAlcoholMax           = 0x01E8; // int32_t
    inline constexpr size_t kSuppressAlcoholMaxRefresh  = 0x01EC; // uint8_t
    inline constexpr size_t kCoin                       = 0x0238; // int32_t
    inline constexpr size_t kBaseAlcoholMax             = 0x023C; // int32_t
    inline constexpr size_t kPersistentAlcoholMaxBonus  = 0x0240; // int32_t
    inline constexpr size_t kConfigAssetPtr             = 0x02D0; // ptr -> Config
    inline constexpr size_t kConfigMaxCoins             = 0x00C4; // int32_t inside Config
    inline constexpr size_t kConfigMaxAlcoholMax        = 0x00D8; // int32_t inside Config
}

namespace main_game {
    inline constexpr size_t kPlayerDrinkerPtr    = 0x00B0; // ABCS_Drinker_Player*
    inline constexpr size_t kBartenderDrinkerPtr = 0x00B8; // ABCS_Drinker_Bartender*
}

namespace drinker_status {
    inline constexpr size_t kOwnerActorPtr              = 0x00A8; // AActor* (ABCS_Drinker*)
    inline constexpr size_t kOnUpdatedAlcoholDelegate   = 0x00D0;
    inline constexpr size_t kOnUpdatedAlcoholMaxDelegate = 0x00E0;
    inline constexpr size_t kIsBusted                   = 0x0120; // uint8_t
    inline constexpr size_t kCurrentAlcohol             = 0x0124; // int32_t
    inline constexpr size_t kPrevAlcohol                = 0x0128; // int32_t
    inline constexpr size_t kAlcoholMax                 = 0x012C; // int32_t
    inline constexpr size_t kAlcoholPercent             = 0x0130; // float
    inline constexpr size_t kAlcoholState               = 0x01A0; // uint8_t
    inline constexpr size_t kOwnerDrinkerWeakPtr        = 0x01C8; // FWeakObjectPtr
}

} // namespace winegod::offsets
