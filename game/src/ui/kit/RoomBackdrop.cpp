#include "ui/kit/RoomBackdrop.h"

#include "engine/renderer/Aligment.h"
#include "engine/renderer/Font.h"
#include "engine/renderer/Renderer.h"
#include "ui/kit/PanelKit.h"

#include <algorithm>

namespace RoomBackdrop
{
    void render(Renderer &renderer, const Font *titleFont, const Font *subtitleFont,
                const std::string &title, const std::string &subtitle,
                const RoomPalette &palette, float width, float height)
    {
        renderer.setBlendMode(Renderer::BlendMode::Blend);
        PanelKit::fillGradient(renderer, Rectf{0.0f, 0.0f, width, height},
                               palette.gradientTop, palette.gradientBottom);

        // Soft horizon glow in the lower-middle of the screen.
        const float glowY = height * 0.62f;
        constexpr int kGlowBands = 14;
        for (int i = 0; i < kGlowBands; ++i)
        {
            const float t = static_cast<float>(i) / static_cast<float>(kGlowBands - 1);
            Color c = palette.horizon;
            c.a = static_cast<std::uint8_t>(10.0f * (1.0f - t));
            renderer.setDrawColor(c);
            const float spread = 20.0f + 18.0f * static_cast<float>(i);
            renderer.fillRect(Rectf{0.0f, glowY - spread, width, spread * 2.0f});
        }

        // Vignette: darkening bands hugging the screen edges.
        constexpr int kVignetteBands = 16;
        for (int i = 0; i < kVignetteBands; ++i)
        {
            const float t = static_cast<float>(i) / static_cast<float>(kVignetteBands);
            Color c = palette.vignette;
            c.a = static_cast<std::uint8_t>(70.0f * (1.0f - t) * (1.0f - t));
            renderer.setDrawColor(c);
            const float inset = static_cast<float>(i) * 6.0f;
            renderer.fillRect(Rectf{inset, inset, width - 2.0f * inset, 6.0f});
            renderer.fillRect(Rectf{inset, height - inset - 6.0f, width - 2.0f * inset, 6.0f});
            renderer.fillRect(Rectf{inset, inset, 6.0f, height - 2.0f * inset});
            renderer.fillRect(Rectf{width - inset - 6.0f, inset, 6.0f, height - 2.0f * inset});
        }

        // Faint frame marking the future art area.
        Color frame = palette.borderLight;
        frame.a = 46;
        renderer.setDrawColor(frame);
        renderer.drawRect(Rectf{24.0f, 24.0f, width - 48.0f, height - 48.0f});
        renderer.drawRect(Rectf{28.0f, 28.0f, width - 56.0f, height - 56.0f});

        // Title banner, top-left.
        const Rectf banner{44.0f, 44.0f, 420.0f, 64.0f};
        Color bannerBg = palette.panelAlt;
        bannerBg.a = 190;
        renderer.setDrawColor(bannerBg);
        renderer.fillRect(banner);
        renderer.setDrawColor(palette.accent);
        renderer.fillRect(Rectf{banner.x, banner.y, 4.0f, banner.h});
        renderer.fillRect(Rectf{banner.x, banner.y + banner.h - 2.0f, banner.w, 2.0f});

        if (titleFont)
            renderer.renderTextInRect(titleFont, title,
                                      Rectf{banner.x + 20.0f, banner.y + 4.0f, banner.w - 28.0f, 34.0f},
                                      palette.selectedText, HorizontalAlign::Left, VerticalAlign::Middle,
                                      false, false, false);
        if (subtitleFont && !subtitle.empty())
            renderer.renderTextInRect(subtitleFont, subtitle,
                                      Rectf{banner.x + 20.0f, banner.y + 38.0f, banner.w - 28.0f, 22.0f},
                                      palette.textDim, HorizontalAlign::Left, VerticalAlign::Middle,
                                      false, false, false);
    }
}
