#pragma once

#include <cstdint>
#include <vector>

namespace winegod::scan {

struct GlassInfo {
    void*   glass     = nullptr; // ABCS_Glass* instance (blueprint subclass aware)
    void*   drinkData = nullptr; // UBCS_DrinkDataAsset*
    int32_t score     = 0;       // +0x4C on the data asset (分数 shown by 查验)
    int32_t proof     = 0;       // +0x34 (ABV / 度数)
    int32_t kindB     = 0;       // +0x5C
    int32_t amount    = 0;       // +0xA8
    double  lateral   = 0.0;     // root+0x110: cup offset along the row axis
    double  height    = 0.0;     // root+0x118: constant for a whole row
    int32_t slotIndex = -1;      // index inside the placement handler array
    bool    hasLateral = false;  // false => position unknown, slotIndex is the key
};

// Walks GUObjectArray, keeps every live glass that actually holds a drink, reads
// the drink data asset and the cup's placement coordinate, then sorts the result
// along the row axis so row order matches what the player sees on screen.
// Game Thread only, read-only.
void ScanGlasses(uintptr_t moduleBase, std::vector<GlassInfo>& out);

} // namespace winegod::scan
