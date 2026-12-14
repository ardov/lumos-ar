#pragma once

enum class HandSide { Left, Right };

namespace Config {
constexpr HandSide dominantHand = HandSide::Right; // Used until the first double pinch.
constexpr float stretchDistance = .48f;            // Distance in meters for a burst.
constexpr float paletteScale = 1.f;                // Size and spacing of the color orbs.
constexpr float aimTolerance = 1.f;                // Higher values allow less precise palm alignment.
constexpr bool soundEnabled = true;

// Keep nine nonzero RGB colors. Zero means off.
constexpr int paletteColors[] = {0xff2420, 0xff630c, 0xffba3d, 0x52ff56, 0x13ffe0,
                                 0x2194ff, 0x9533ff, 0xff329c, 0xffefcf};
static_assert(stretchDistance > .075f && paletteScale > 0 && aimTolerance > 0);
static_assert(sizeof(paletteColors) / sizeof(int) == 9);
static_assert([] {
    for (int rgb : paletteColors)
        if (rgb <= 0 || rgb > 0xffffff)
            return false;
    return true;
}());
} // namespace Config
