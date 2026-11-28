#include "battle/systems/CombatAnimationSystem.h"

#include "battle/unit/StatusEffect.h"
#include "config/GameConstants.h"
#include "engine/data/TileMapData.h"
#include "engine/math/MathUtils.h"
#include "engine/renderer/Camera.h"
#include "engine/renderer/Color.h"
#include "engine/renderer/Renderer.h"
#include "engine/renderer/Texture.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <memory>

namespace
{
    // Placeholder colors until sprite VFX exist — keyed off effect-id substrings.
    Color effectColor(const std::string &id)
    {
        if (id == "poison" || id == "burn")
            return statusTickVisual(statusTypeFromString(id)).ringColor;
        if (id.find("heal") != std::string::npos)
            return Color{120, 255, 140, 255}; // heal — soft green
        if (id.find("buff") != std::string::npos)
            return Color{120, 190, 255, 255}; // buff — cool blue
        if (id.find("debuff") != std::string::npos)
            return Color{200, 120, 255, 255}; // debuff — violet
        if (id.find("hit") != std::string::npos || id.find("impact") != std::string::npos)
            return Color{255, 90, 60, 255}; // hit impact — hot red
        if (id.find("dodg") != std::string::npos || id.find("miss") != std::string::npos)
            return Color{230, 230, 230, 255}; // dodge — white whoosh
        return Color{255, 200, 90, 255};      // casts/story beats — amber
    }

    // Ring between inner and outer radius, drawn as two sampled circle
    // outlines. The previous integer-scanline disc was fine everywhere except
    // the top/bottom poles, where adjacent rows collapse into short horizontal
    // bars that read as "red line" artifacts at ~π and ~3π/2. Outlines (with
    // integer-snapped endpoints) stay clean regardless of radius.
    void drawRing(Renderer *renderer, Vec2f center, float inner, float outer, const Color &color)
    {
        renderer->setBlendMode(Renderer::BlendMode::Blend);

        const float cx = std::round(center.x);
        const float cy = std::round(center.y);

        const float maxR = std::max(inner, outer);
        const int steps = std::max(16, static_cast<int>(std::ceil(6.28318530f * maxR / 1.5f)));
        const float dTheta = 6.28318530f / static_cast<float>(steps);

        auto drawCircle = [&](float radius, const Color &col)
        {
            renderer->setDrawColor(col);
            Vec2f prev{std::round(cx + radius), std::round(cy)};
            for (int i = 1; i <= steps; ++i)
            {
                const float a = static_cast<float>(i) * dTheta;
                const Vec2f next{std::round(cx + radius * std::cos(a)),
                                 std::round(cy + radius * std::sin(a))};
                renderer->drawLine(prev, next);
                prev = next;
            }
        };

        drawCircle(outer, color);
        drawCircle(inner, color);
    }

    void drawFlame(Renderer *renderer, Vec2f center, float size, float alpha)
    {
        const auto shape = [&](const auto &points, FColor color)
        {
            std::vector<Renderer::Vertex> vertices;
            std::vector<int> indices;
            vertices.push_back(Renderer::Vertex{center, color});
            for (const Vec2f point : points)
                vertices.push_back(Renderer::Vertex{center + point * size, color});
            for (int i = 1; i <= static_cast<int>(points.size()); ++i)
            {
                indices.push_back(0);
                indices.push_back(i);
                indices.push_back(i == static_cast<int>(points.size()) ? 1 : i + 1);
            }
            renderer->drawGeometry(vertices, indices);
        };
        renderer->setBlendMode(Renderer::BlendMode::Blend);
        shape(std::array<Vec2f, 9>{Vec2f{0.0f, 0.55f}, Vec2f{-0.42f, 0.40f},
                                   Vec2f{-0.52f, 0.05f}, Vec2f{-0.36f, -0.30f},
                                   Vec2f{-0.28f, -0.08f}, Vec2f{0.05f, -0.75f},
                                   Vec2f{0.16f, -0.35f}, Vec2f{0.40f, -0.18f},
                                   Vec2f{0.48f, 0.25f}},
              FColor{1.0f, 0.30f, 0.02f, alpha});
        shape(std::array<Vec2f, 6>{Vec2f{0.0f, 0.49f}, Vec2f{-0.25f, 0.31f},
                                   Vec2f{-0.24f, 0.07f}, Vec2f{0.05f, -0.34f},
                                   Vec2f{0.12f, -0.08f}, Vec2f{0.29f, 0.25f}},
              FColor{1.0f, 0.82f, 0.10f, alpha});
    }
}

void CombatAnimationSystem::enqueue(const std::string &id, float ttl)
{
    Event ev;
    ev.id = id;
    ev.anchored = false;
    ev.ttl = std::max(0.0f, ttl);

    auto effect = std::make_unique<TimedState>(ev.ttl);
    ev.effectState = effect.get();
    ev.animator.addState("effect", std::move(effect));
    ev.animator.addState("done", std::make_unique<AnimationState>());
    ev.animator.addTransition("effect", "done", ""); // exit-time: when ttl elapses
    ev.animator.play("effect");

    m_events.push_back(std::move(ev));
}

void CombatAnimationSystem::enqueue(const std::string &id, Vec2i tilePos, float ttl)
{
    enqueue(id, ttl);
    m_events.back().anchored = true;
    m_events.back().tilePos = tilePos;
}

void CombatAnimationSystem::update(float dt)
{
    for (Event &ev : m_events)
    {
        if (ev.animator.isActive())
            ev.animator.update(dt);
    }

    // The Animator flips an expired effect to "done"; that's the removal signal.
    m_events.erase(std::remove_if(m_events.begin(), m_events.end(),
                                  [](const Event &ev)
                                  { return ev.animator.currentStateName() == "done"; }),
                   m_events.end());
}

void CombatAnimationSystem::render(Renderer *renderer, const battleworld::AnchorContext &ctx) const
{
    if (!renderer || m_events.empty())
        return;

    const float s = static_cast<float>(ctx.scale) * ctx.camera.getZoom();
    const float halfTW = static_cast<float>(ctx.mapData.tileWidth) * s * 0.5f;
    const float halfTH = static_cast<float>(ctx.mapData.tileHeight) * s * 0.5f;

    for (const Event &ev : m_events)
    {
        if (!ev.animator.isActive() || ev.animator.currentStateName() != "effect" || !ev.effectState)
            continue;

        const float p = ev.effectState->progress();

        const Vec2f viewport = ctx.camera.getViewportSize();
        const Vec2f anchor = ev.anchored
                                 ? battleworld::tileFeetAnchor(ctx, ev.tilePos)
                                 : Vec2f{viewport.x * 0.5f, viewport.y * 0.5f};

        const auto vis = m_visuals.find(ev.id);
        if (ev.id == "fire")
        {
            const float alpha = std::min(1.0f, p / 0.25f) * std::min(1.0f, (1.0f - p) / 0.35f);
            Vec2f center = anchor;
            center.y -= halfTH * (2.0f + p * 0.6f);
            drawFlame(renderer, center, halfTW * 1.2f, alpha);
            continue;
        }
        if (vis != m_visuals.end() && vis->second.sprite && vis->second.motion == SpriteMotion::FadeInHoldRise)
        {
            // Sit at the middle of the unit rather than its feet: a 0.5H iso
            // sprite is roughly four half-tile-heights tall, so two of them up
            // from the feet lands on the torso.
            Vec2f center = anchor;
            center.y -= halfTH * 2.0f;

            // Fade in over the first 30%, hold, then rise and fade away.
            const float FADE_IN_END = 0.30f;
            const float RISE_START = 0.55f;
            float alpha = 0.0f;
            float rise = 0.0f;
            if (p < FADE_IN_END)
            {
                alpha = p / FADE_IN_END;
            }
            else if (p < RISE_START)
            {
                alpha = 1.0f;
            }
            else
            {
                const float k = (p - RISE_START) / (1.0f - RISE_START);
                alpha = 1.0f - k;
                rise = k * halfTH * 1.6f;
            }
            center.y -= rise;

            const Visual &v = vis->second;
            const Vec2f texSize = renderer->getTextureSize(v.sprite);
            const float w = halfTW * 2.0f * v.scale;
            const float h = w * (texSize.y > 0.0f ? texSize.y / texSize.x : 1.0f);

            renderer->setBlendMode(Renderer::BlendMode::Blend);
            renderer->setTextureAlphaMod(v.sprite, alpha * (static_cast<float>(v.tint.a) / 255.0f));
            renderer->drawTexture(v.sprite,
                                  Recti{0, 0, static_cast<int>(texSize.x), static_cast<int>(texSize.y)},
                                  Rectf{center.x - w * 0.5f, center.y - h * 0.5f, w, h});
            // Alpha mod is global renderer state — leave it clean for the rest
            // of the frame.
            renderer->setTextureAlphaMod(v.sprite, 1.0f);
            continue;
        }

        // Expand outward while fading: pop at the moment of impact, then dissolve.
        const float e = easeOutCubic(p);
        const float inner = halfTW * 0.35f;
        const float outer = halfTW * (0.35f + 1.05f * e);

        Color color = effectColor(ev.id);
        color.a = static_cast<std::uint8_t>(255.0f * (1.0f - p));
        drawRing(renderer, anchor, inner, outer, color);
    }
}

void CombatAnimationSystem::setVisual(const std::string &id, Visual visual)
{
    m_visuals[id] = visual;
}

void CombatAnimationSystem::clear()
{
    m_events.clear();
}