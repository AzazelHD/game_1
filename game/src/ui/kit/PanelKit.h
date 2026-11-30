#pragma once

#include "engine/math/Rect.h"
#include "engine/math/Vec2.h"
#include "engine/renderer/Color.h"
#include "ui/kit/RoomTheme.h"

#include <string>
#include <vector>

class Font;
class Renderer;

// Drawing helpers shared by the room scenes and the big centred windows, so
// every themed surface has the same frame, header, tab strip and scrollbar.
namespace PanelKit
{
    [[nodiscard]] Color lerpColor(Color a, Color b, float t);

    // Vertical gradient built from horizontal bands.
    void fillGradient(Renderer &renderer, Rectf rect, Color top, Color bottom, int bands = 72);

    // Filled panel with a double border and accent corner ticks.
    void drawFrame(Renderer &renderer, Rectf rect, const RoomPalette &palette);

    // Title bar across the top of a panel. Returns the area below it.
    Rectf drawHeader(Renderer &renderer, const Font *font, Rectf panel, const std::string &title,
                     const RoomPalette &palette, float height = 40.0f);

    // Inset sub-area (list, detail pane) with a subtle border.
    void drawWell(Renderer &renderer, Rectf rect, const RoomPalette &palette);

    // Row highlight: filled bar with an accent edge.
    void drawSelection(Renderer &renderer, Rectf rect, const RoomPalette &palette);

    // Horizontal tab strip with Q/E hints at the ends. Tabs that do not fit
    // are scrolled so the active tab is always visible.
    void drawTabs(Renderer &renderer, const Font *font, Rectf strip,
                  const std::vector<std::string> &labels, int active,
                  const RoomPalette &palette);

    void drawScrollbar(Renderer &renderer, Rectf track, int total, int visible, int first,
                       const RoomPalette &palette);

    // Value chip such as "Gold 1250".
    void drawChip(Renderer &renderer, const Font *font, Rectf rect, const std::string &text,
                  const RoomPalette &palette);

    // Footer line of key hints, centred.
    void drawHintBar(Renderer &renderer, const Font *font, Rectf rect, const std::string &text,
                     const RoomPalette &palette);

    // Index of the first visible row so `selected` stays inside a window of
    // `visible` rows.
    [[nodiscard]] int scrollToKeepVisible(int first, int selected, int visible, int total);
}
