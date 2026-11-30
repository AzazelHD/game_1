#include "ui/kit/PanelKit.h"

#include "engine/renderer/Aligment.h"
#include "engine/renderer/Font.h"
#include "engine/renderer/Renderer.h"

#include <algorithm>
#include <cmath>

namespace
{
    constexpr float kCornerTick = 10.0f;

    void textIn(Renderer &renderer, const Font *font, const std::string &text, Rectf rect,
                Color color, HorizontalAlign h, VerticalAlign v = VerticalAlign::Middle)
    {
        if (!font)
            return;
        renderer.renderTextInRect(font, text, rect, color, h, v, false, false, false);
    }
}

namespace PanelKit
{
    Color lerpColor(Color a, Color b, float t)
    {
        t = std::clamp(t, 0.0f, 1.0f);
        const auto mix = [t](std::uint8_t x, std::uint8_t y)
        {
            return static_cast<std::uint8_t>(std::lround(static_cast<float>(x) + (static_cast<float>(y) - static_cast<float>(x)) * t));
        };
        return Color{mix(a.r, b.r), mix(a.g, b.g), mix(a.b, b.b), mix(a.a, b.a)};
    }

    void fillGradient(Renderer &renderer, Rectf rect, Color top, Color bottom, int bands)
    {
        bands = std::max(1, bands);
        const float bandH = rect.h / static_cast<float>(bands);
        for (int i = 0; i < bands; ++i)
        {
            const float t = bands == 1 ? 0.0f : static_cast<float>(i) / static_cast<float>(bands - 1);
            renderer.setDrawColor(lerpColor(top, bottom, t));
            // Overlap by a pixel so fractional band heights leave no seams.
            renderer.fillRect(Rectf{rect.x, rect.y + bandH * static_cast<float>(i), rect.w, bandH + 1.0f});
        }
    }

    void drawFrame(Renderer &renderer, Rectf rect, const RoomPalette &palette)
    {
        renderer.setBlendMode(Renderer::BlendMode::Blend);
        renderer.setDrawColor(palette.panel);
        renderer.fillRect(rect);

        renderer.setDrawColor(palette.border);
        renderer.drawRect(rect);
        renderer.setDrawColor(palette.borderLight);
        renderer.drawRect(Rectf{rect.x + 2.0f, rect.y + 2.0f, rect.w - 4.0f, rect.h - 4.0f});

        renderer.setDrawColor(palette.accent);
        const float x0 = rect.x;
        const float y0 = rect.y;
        const float x1 = rect.x + rect.w - 1.0f;
        const float y1 = rect.y + rect.h - 1.0f;
        renderer.fillRect(Rectf{x0, y0, kCornerTick, 2.0f});
        renderer.fillRect(Rectf{x0, y0, 2.0f, kCornerTick});
        renderer.fillRect(Rectf{x1 - kCornerTick + 1.0f, y0, kCornerTick, 2.0f});
        renderer.fillRect(Rectf{x1 - 1.0f, y0, 2.0f, kCornerTick});
        renderer.fillRect(Rectf{x0, y1 - 1.0f, kCornerTick, 2.0f});
        renderer.fillRect(Rectf{x0, y1 - kCornerTick + 1.0f, 2.0f, kCornerTick});
        renderer.fillRect(Rectf{x1 - kCornerTick + 1.0f, y1 - 1.0f, kCornerTick, 2.0f});
        renderer.fillRect(Rectf{x1 - 1.0f, y1 - kCornerTick + 1.0f, 2.0f, kCornerTick});
    }

    Rectf drawHeader(Renderer &renderer, const Font *font, Rectf panel, const std::string &title,
                     const RoomPalette &palette, float height)
    {
        const Rectf bar{panel.x + 4.0f, panel.y + 4.0f, panel.w - 8.0f, height};
        renderer.setDrawColor(palette.header);
        renderer.fillRect(bar);
        renderer.setDrawColor(palette.accent);
        renderer.fillRect(Rectf{bar.x, bar.y + bar.h - 2.0f, bar.w, 2.0f});
        textIn(renderer, font, title, Rectf{bar.x + 16.0f, bar.y, bar.w - 32.0f, bar.h - 2.0f},
               palette.selectedText, HorizontalAlign::Left);

        const float top = bar.y + bar.h + 8.0f;
        return Rectf{panel.x + 12.0f, top, panel.w - 24.0f, panel.y + panel.h - top - 10.0f};
    }

    void drawWell(Renderer &renderer, Rectf rect, const RoomPalette &palette)
    {
        renderer.setDrawColor(palette.panelAlt);
        renderer.fillRect(rect);
        renderer.setDrawColor(palette.border);
        renderer.drawRect(rect);
    }

    void drawSelection(Renderer &renderer, Rectf rect, const RoomPalette &palette)
    {
        renderer.setDrawColor(palette.selectedBg);
        renderer.fillRect(rect);
        renderer.setDrawColor(palette.accent);
        renderer.fillRect(Rectf{rect.x, rect.y, 3.0f, rect.h});
    }

    void drawTabs(Renderer &renderer, const Font *font, Rectf strip,
                  const std::vector<std::string> &labels, int active, const RoomPalette &palette)
    {
        if (!font || labels.empty())
            return;

        constexpr float kPad = 14.0f;
        constexpr float kGap = 4.0f;
        constexpr float kArrowW = 28.0f;

        std::vector<float> widths;
        widths.reserve(labels.size());
        for (const std::string &label : labels)
            widths.push_back(renderer.measureText(font, label).x + 2.0f * kPad);

        const float usable = strip.w - 2.0f * kArrowW;
        const int count = static_cast<int>(labels.size());
        active = std::clamp(active, 0, count - 1);

        // Grow a window of tabs around the active one until it no longer fits.
        int first = active;
        int last = active;
        float used = widths[static_cast<std::size_t>(active)];
        bool grew = true;
        while (grew)
        {
            grew = false;
            if (last + 1 < count && used + kGap + widths[static_cast<std::size_t>(last + 1)] <= usable)
            {
                ++last;
                used += kGap + widths[static_cast<std::size_t>(last)];
                grew = true;
            }
            if (first > 0 && used + kGap + widths[static_cast<std::size_t>(first - 1)] <= usable)
            {
                --first;
                used += kGap + widths[static_cast<std::size_t>(first)];
                grew = true;
            }
        }

        textIn(renderer, font, "Q", Rectf{strip.x, strip.y, kArrowW, strip.h}, palette.accent,
               HorizontalAlign::Center);
        textIn(renderer, font, "E", Rectf{strip.x + strip.w - kArrowW, strip.y, kArrowW, strip.h},
               palette.accent, HorizontalAlign::Center);

        float x = strip.x + kArrowW + (usable - used) * 0.5f;
        for (int i = first; i <= last; ++i)
        {
            const float w = widths[static_cast<std::size_t>(i)];
            const Rectf tab{x, strip.y + 2.0f, w, strip.h - 2.0f};
            const bool isActive = (i == active);
            renderer.setDrawColor(isActive ? palette.header : palette.panelAlt);
            renderer.fillRect(tab);
            renderer.setDrawColor(isActive ? palette.borderLight : palette.border);
            renderer.drawRect(tab);
            if (isActive)
            {
                renderer.setDrawColor(palette.accent);
                renderer.fillRect(Rectf{tab.x, tab.y, tab.w, 3.0f});
            }
            textIn(renderer, font, labels[static_cast<std::size_t>(i)], tab,
                   isActive ? palette.selectedText : palette.textDim, HorizontalAlign::Center);
            x += w + kGap;
        }
    }

    void drawScrollbar(Renderer &renderer, Rectf track, int total, int visible, int first,
                       const RoomPalette &palette)
    {
        if (total <= visible || visible <= 0)
            return;

        renderer.setDrawColor(palette.panelAlt);
        renderer.fillRect(track);
        renderer.setDrawColor(palette.border);
        renderer.drawRect(track);

        const float ratio = static_cast<float>(visible) / static_cast<float>(total);
        const float thumbH = std::max(18.0f, track.h * ratio);
        const int maxFirst = total - visible;
        const float t = maxFirst > 0 ? static_cast<float>(std::clamp(first, 0, maxFirst)) / static_cast<float>(maxFirst) : 0.0f;
        renderer.setDrawColor(palette.accentDim);
        renderer.fillRect(Rectf{track.x + 1.0f, track.y + (track.h - thumbH) * t, track.w - 2.0f, thumbH});
    }

    void drawChip(Renderer &renderer, const Font *font, Rectf rect, const std::string &text,
                  const RoomPalette &palette)
    {
        renderer.setDrawColor(palette.panelAlt);
        renderer.fillRect(rect);
        renderer.setDrawColor(palette.accentDim);
        renderer.drawRect(rect);
        textIn(renderer, font, text, rect, palette.gold, HorizontalAlign::Center);
    }

    void drawHintBar(Renderer &renderer, const Font *font, Rectf rect, const std::string &text,
                     const RoomPalette &palette)
    {
        renderer.setDrawColor(palette.border);
        renderer.fillRect(Rectf{rect.x, rect.y, rect.w, 1.0f});
        textIn(renderer, font, text, rect, palette.textDim, HorizontalAlign::Center);
    }

    int scrollToKeepVisible(int first, int selected, int visible, int total)
    {
        if (visible <= 0 || total <= visible)
            return 0;
        if (selected < first)
            first = selected;
        if (selected >= first + visible)
            first = selected - visible + 1;
        return std::clamp(first, 0, total - visible);
    }
}
