#pragma once

#include "engine/math/Rect.h"
#include "ui/kit/RoomTheme.h"

#include <string>

class Font;
class Renderer;

// Full-screen placeholder backdrop for a room: vertical gradient, horizon
// glow, vignette, title banner (top-left) and a faint frame marking where the
// room art will go. Everything is drawn behind the UI, so real art can replace
// it without touching the layout.
namespace RoomBackdrop
{
    void render(Renderer &renderer, const Font *titleFont, const Font *subtitleFont,
                const std::string &title, const std::string &subtitle,
                const RoomPalette &palette, float width, float height);
}
