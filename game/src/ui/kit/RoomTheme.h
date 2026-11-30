#pragma once

#include "engine/renderer/Color.h"

// Per-room visual identity. Rooms pick a ThemeId; every kit component
// (backdrop, panels, tabs, corner menu) reads colours from the palette so a
// room can be re-skinned by changing one value.
enum class ThemeId
{
    Navy,
    Warm,
};

struct RoomPalette
{
    // Backdrop
    Color gradientTop;
    Color gradientBottom;
    Color horizon;
    Color vignette;

    // Panels
    Color panel;
    Color panelAlt;
    Color border;
    Color borderLight;
    Color accent;
    Color accentDim;
    Color header;

    // Text
    Color text;
    Color textDim;
    Color selectedText;
    Color selectedBg;
    Color gold;
    Color danger;
    Color success;
};

namespace RoomTheme
{
    inline constexpr RoomPalette kNavy{
        .gradientTop = Color{0x0F, 0x16, 0x26, 255},
        .gradientBottom = Color{0x2A, 0x3A, 0x58, 255},
        .horizon = Color{0x3A, 0x4E, 0x72, 255},
        .vignette = Color{0x05, 0x08, 0x12, 255},
        .panel = Color{0x1B, 0x23, 0x33, 240},
        .panelAlt = Color{0x14, 0x1B, 0x28, 235},
        .border = Color{0x4A, 0x5C, 0x7A, 255},
        .borderLight = Color{0x7E, 0x92, 0xB4, 255},
        .accent = Color{0xD8, 0xB6, 0x57, 255},
        .accentDim = Color{0x8A, 0x74, 0x3A, 255},
        .header = Color{0x24, 0x31, 0x49, 255},
        .text = Color{0xE7, 0xE2, 0xD8, 255},
        .textDim = Color{0x9A, 0xA6, 0xBA, 255},
        .selectedText = Color{0xFF, 0xF6, 0xC2, 255},
        .selectedBg = Color{0x3A, 0x4C, 0x6C, 220},
        .gold = Color{0xE0, 0xBE, 0x5A, 255},
        .danger = Color{0xC4, 0x55, 0x55, 255},
        .success = Color{0x5F, 0xB3, 0x7D, 255},
    };

    inline constexpr RoomPalette kWarm{
        .gradientTop = Color{0x3A, 0x22, 0x12, 255},
        .gradientBottom = Color{0x9A, 0x62, 0x30, 255},
        .horizon = Color{0xB8, 0x80, 0x44, 255},
        .vignette = Color{0x14, 0x08, 0x02, 255},
        .panel = Color{0x2E, 0x1E, 0x14, 242},
        .panelAlt = Color{0x24, 0x17, 0x0E, 238},
        .border = Color{0x8C, 0x62, 0x34, 255},
        .borderLight = Color{0xD2, 0xA2, 0x62, 255},
        .accent = Color{0xE8, 0xB8, 0x5A, 255},
        .accentDim = Color{0x9C, 0x74, 0x34, 255},
        .header = Color{0x45, 0x2C, 0x18, 255},
        .text = Color{0xF2, 0xE6, 0xD0, 255},
        .textDim = Color{0xBC, 0xA4, 0x82, 255},
        .selectedText = Color{0xFF, 0xF1, 0xC8, 255},
        .selectedBg = Color{0x6A, 0x44, 0x22, 230},
        .gold = Color{0xF0, 0xC4, 0x5C, 255},
        .danger = Color{0xCC, 0x5A, 0x4A, 255},
        .success = Color{0x7A, 0xB6, 0x6A, 255},
    };

    inline const RoomPalette &palette(ThemeId id)
    {
        return id == ThemeId::Warm ? kWarm : kNavy;
    }
}
