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
    int32_t order     = 0;       // slot order in GUObjectArray
};

// Walks GUObjectArray, keeps every live glass that actually holds a drink, and
// reads the drink data asset attached to it. Game Thread only, read-only.
void ScanGlasses(uintptr_t moduleBase, std::vector<GlassInfo>& out);

} // namespace winegod::scan
