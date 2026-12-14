#pragma once

#include <cstdint>
#include <cstddef>

namespace winegod::offsets {

// Verified against game binary:
//   PUKEY_GODDESS_SHOT_TRICK\Binaries\Win64\PUKEY_GODDESS_SHOT_TRICK-Win64-Shipping.exe
//   ProductVersion / FileVersion : ++UE5+Release-5.8-CL-58902052 (5.8.4.0)
//   PE TimeDateStamp             : 0xE5534AB5   (current Steam build, re-derived 2026-12-13)
//   PE SizeOfImage               : 0x093E0000
//   PE CheckSum                  : 0x090612E3
// All addresses below are RVAs relative to the main executable module base.
//
// NOTE: v1.0.0 shipped against TimeDateStamp 0x231E6451 / SizeOfImage 0x093D9000.
// The current Steam build shifted the whole image, so every code/data RVA was
// re-derived from the live binary. Engine ABI (struct offsets) is unchanged.

inline constexpr wchar_t kTargetExeName[] = L"PUKEY_GODDESS_SHOT_TRICK-Win64-Shipping.exe";
inline constexpr uint32_t kExpectedTimeDateStamp = 0xE5534AB5u;
inline constexpr uint32_t kExpectedSizeOfImage   = 0x093E0000u;

// --- UE 5.8 Core Globals (verified from FWeakObjectPtr::Get @ RVA 0x1504B00) ---
inline constexpr uintptr_t kRvaGUObjectArrayObjects     = 0x0891DB00; // FUObjectItem** chunk table
inline constexpr uintptr_t kRvaGUObjectArrayNumElements = 0x0891DB08; // int32_t

// --- UE 5.8 Core Functions ---
inline constexpr uintptr_t kRvaWeakObjectPtrGet         = 0x01504B00; // UObject* (const FWeakObjectPtr*)
inline constexpr uintptr_t kRvaProcessMulticastDelegate = 0x02302F10; // void (const void* delegate, void* params)

// --- /Script/Bacchus Cached StaticClass UClass* Globals (from Z_Construct_* thunks) ---
inline constexpr uintptr_t kRvaClassDrinkerStatusComponent   = 0x08AFE7B8; // UBCS_DrinkerStatusComponent::StaticClass()
inline constexpr uintptr_t kRvaClassDrinker                  = 0x08AFE968; // ABCS_Drinker::StaticClass()
inline constexpr uintptr_t kRvaClassDrinkerBartender         = 0x08AFEDA0; // ABCS_Drinker_Bartender::StaticClass()
inline constexpr uintptr_t kRvaClassDrinkerPlayer            = 0x08AFEF20; // ABCS_Drinker_Player::StaticClass()
inline constexpr uintptr_t kRvaClassMainGameSubsystem        = 0x08AFFFC8; // UBCS_MainGameSubsystem::StaticClass()
inline constexpr uintptr_t kRvaClassPlayerProgressSubsystem   = 0x08B003D0; // UBCS_PlayerProgressSubsystem::StaticClass()
inline constexpr uintptr_t kRvaClassGlass                     = 0x08B004C0; // ABCS_Glass::StaticClass()
inline constexpr uintptr_t kRvaClassGlassPlacementHandler      = 0x08AFFCE0; // UBCS_GlassPlacementHandler::StaticClass()
inline constexpr uintptr_t kRvaClassDrinkDataAsset            = 0x08AFEDD0; // UBCS_DrinkDataAsset::StaticClass()

// --- /Script/Bacchus Native Functions ---
// UBCS_DrinkerStatusComponent::SetAlcoholMax(this, int32 NewMax) -> void (clamps < 0 to 0,
// recomputes AlcoholPercent, broadcasts OnUpdatedAlcoholMax)
inline constexpr uintptr_t kRvaDrinkerStatusSetAlcoholMax = 0x04DAB330;
// UBCS_DrinkerStatusComponent::SetCurrentAlcohol(this, int32 NewAlcohol, bool bUpdatePrev) -> void
inline constexpr uintptr_t kRvaDrinkerStatusSetCurrentAlcohol = 0x04DAB3A0;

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
    inline constexpr size_t kUStructSuperStructOffset    = 0x40; // UStruct* (hierarchy walk)
}

namespace player_progress {
    inline constexpr size_t kOnCoinChangedDelegate       = 0x0040;
    inline constexpr size_t kOnAlcoholMaxChangedDelegate = 0x00A0;
    inline constexpr size_t kCachedAlcoholMax             = 0x01E8; // int32_t
    inline constexpr size_t kSuppressAlcoholMaxRefresh    = 0x01EC; // uint8_t
    inline constexpr size_t kCoin                         = 0x0238; // int32_t
    inline constexpr size_t kBaseAlcoholMax               = 0x023C; // int32_t
    inline constexpr size_t kPersistentAlcoholMaxBonus     = 0x0240; // int32_t
    inline constexpr size_t kConfigAssetPtr                = 0x02D0; // ptr -> Config
    inline constexpr size_t kConfigMaxCoins                = 0x00C4; // int32_t inside Config
    inline constexpr size_t kConfigMaxAlcoholMax           = 0x00D8; // int32_t inside Config
}

namespace main_game {
    inline constexpr size_t kPlayerDrinkerPtr    = 0x00B0; // ABCS_Drinker_Player*
    inline constexpr size_t kBartenderDrinkerPtr = 0x00B8; // ABCS_Drinker_Bartender*
}

namespace drinker {
    inline constexpr size_t kStatusComponentPtr  = 0x0340; // UBCS_DrinkerStatusComponent*
}

namespace drinker_status {
    inline constexpr size_t kOwnerActorPtr              = 0x00A8; // AActor* (ABCS_Drinker*)    inline constexpr size_t kOnUpdatedAlcoholDelegate   = 0x00D0;
    inline constexpr size_t kOnUpdatedAlcoholMaxDelegate = 0x00E0;
    inline constexpr size_t kIsBusted                   = 0x0120; // uint8_t
    inline constexpr size_t kCurrentAlcohol             = 0x0124; // int32_t
    inline constexpr size_t kPrevAlcohol                = 0x0128; // int32_t
    inline constexpr size_t kAlcoholMax                 = 0x012C; // int32_t
    inline constexpr size_t kAlcoholPercent             = 0x0130; // float
    inline constexpr size_t kAlcoholState               = 0x01A0; // uint8_t
    inline constexpr size_t kOwnerDrinkerWeakPtr        = 0x01C8; // FWeakObjectPtr
}

namespace glass {
    // UBCS_DrinkDataAsset* attached to a spawned cup (verified live: 3 cups on the
    // 查验 board each carried a distinct asset, proof 50 / 10 / 20).
    inline constexpr size_t kDrinkDataAssetPtr = 0x02E0;

    // Root component (USceneComponent*) of the cup actor.
    inline constexpr size_t kRootComponent = 0x01B8;

    // Two identical transform blocks live on the root component (base 0x100 and
    // 0x138, stride 0x38). Inside each block the 3 doubles are laid out as
    //   +0x08 depth  (constant for a whole row of cups)
    //   +0x10 lateral (the only component that differs between cups on the board)
    //   +0x18 height (constant for a whole row)
    // Verified live on a 3-cup board: depth 0, lateral 0 / +26 / -26, height -140.
    inline constexpr size_t kLateralCoord = 0x0110; // double
    inline constexpr size_t kHeightCoord  = 0x0118; // double
}

namespace glass_placement {
    // TArray<ABCS_Glass*> in UBCS_GlassPlacementHandler holding the cups in the
    // game's own placement order (verified live: exactly the 3 board cups).
    inline constexpr size_t kGlassesArray = 0x0310; // {ptr, num, max}
}

namespace drink_data {
    inline constexpr size_t kProof  = 0x0034; // int32_t (degrees / ABV)
    inline constexpr size_t kScore  = 0x004C; // int32_t (分数 the 查验 UI reveals)
    inline constexpr size_t kKindB  = 0x005C; // int32_t (drink category)
    inline constexpr size_t kAmount = 0x00A8; // int32_t
}

} // namespace winegod::offsets
