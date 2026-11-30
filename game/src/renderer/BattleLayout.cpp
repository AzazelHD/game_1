#include "renderer/BattleLayout.h"

#include "config/UiTuning.h"
#include "engine/renderer/Camera.h"

#include <algorithm>
#include <cmath>

namespace
{
    constexpr float kRailFraction = Tuning::Layout::kRailFraction;
    constexpr int kRailMin = Tuning::Layout::kRailMin;
    constexpr int kRailMax = Tuning::Layout::kRailMax;

    // artScale is the largest whole multiple of the baseline that fits the window
    // height, so the world buffer and the sizes baked into it stay whole and
    // crisp, and tiles never render larger than the baseline ratio. worldScale is
    // the continuous ratio (window height / baseline); the remainder between the
    // two (e.g. 900p: 2.5 vs 2) is folded into the battle camera's zoom by
    // BattleState so tiles keep the same size relative to the window.
    constexpr float kBaselineViewH = Tuning::Layout::kBaselineViewH;
}

BattleLayout computeBattleLayout(int outW, int outH, BattleLayoutMode mode)
{
    BattleLayout layout;
    layout.output = Vec2i{outW, outH};
    layout.mode = mode;
    if (outW <= 0 || outH <= 0)
        return layout;

    const int artScale = static_cast<int>(std::floor(static_cast<float>(outH) / kBaselineViewH));
    layout.artScale = std::clamp(artScale, 1, 8);
    layout.worldScale = std::max(static_cast<float>(outH) / kBaselineViewH, 1.0f);

    if (mode == BattleLayoutMode::Fullscreen)
    {
        layout.railW = 0;
        layout.playRect = Recti{0, 0, outW, outH};
        return layout;
    }

    int rail = static_cast<int>(std::lround(static_cast<float>(outW) * kRailFraction));
    rail = std::clamp(rail, kRailMin, kRailMax);
    // Never let the rails squeeze the play field below half the window.
    rail = std::min(rail, outW / 4);

    layout.railW = rail;
    layout.playRect = Recti{rail, 0, outW - 2 * rail, outH};
    return layout;
}

void preserveBattleLayoutView(Camera &camera, const Camera &previous,
                              const BattleLayout &oldLayout, const BattleLayout &newLayout)
{
    const float newBlitScale = std::min(static_cast<float>(newLayout.output.x) / newLayout.playRect.w,
                                        static_cast<float>(newLayout.output.y) / newLayout.playRect.h);
    const Vec2f oldCentre{oldLayout.output.x * 0.5f, oldLayout.output.y * 0.5f};
    const Vec2f newOrigin{
        (newLayout.output.x - newLayout.playRect.w * newBlitScale) * 0.5f,
        (newLayout.output.y - newLayout.playRect.h * newBlitScale) * 0.5f};
    const float oldScale = previous.getZoom() * previous.getRenderScale();
    const float newScale = camera.getZoom() * camera.getRenderScale();
    const Vec2f worldCentre = previous.getOffset() + previous.getViewportSize() * (0.5f / oldScale);
    camera.setOffset(worldCentre - (oldCentre - newOrigin) * (1.0f / (newScale * newBlitScale)));
}

Rectf rightRailInDesignSpace(const BattleLayout &layout, float designW, float designH)
{
    const float outW = static_cast<float>(layout.output.x);
    const float outH = static_cast<float>(layout.output.y);
    if (outW <= 0.0f || outH <= 0.0f || designW <= 0.0f || designH <= 0.0f)
        return Rectf{0.0f, 0.0f, 0.0f, 0.0f};

    const float scale = std::min(outW / designW, outH / designH);
    const float offsetX = (outW - designW * scale) * 0.5f;
    const float left = (static_cast<float>(layout.playRect.x + layout.playRect.w) - offsetX) / scale;
    const float right = (outW - offsetX) / scale;
    return Rectf{left, 0.0f, right - left, designH};
}

Rectf playRectInDesignSpace(const BattleLayout &layout, float designW, float designH)
{
    const float outW = static_cast<float>(layout.output.x);
    const float outH = static_cast<float>(layout.output.y);
    if (outW <= 0.0f || outH <= 0.0f || designW <= 0.0f || designH <= 0.0f)
        return Rectf{0.0f, 0.0f, designW, designH};

    // Same uniform letterbox the renderer applies to the design canvas.
    const float scale = std::min(outW / designW, outH / designH);
    const float offsetX = (outW - designW * scale) * 0.5f;

    const float left = std::max(0.0f, (static_cast<float>(layout.playRect.x) - offsetX) / scale);
    const float right = std::min(designW, (static_cast<float>(layout.playRect.x + layout.playRect.w) - offsetX) / scale);
    return Rectf{left, 0.0f, std::max(0.0f, right - left), designH};
}
