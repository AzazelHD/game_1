#include "battle/controllers/MovementAnimationController.h"

#include "engine/math/MathUtils.h"

#include <algorithm>
#include <cmath>

void MovementAnimationController::begin(Unit *unit, std::vector<MoveSegment> segments,
                                        std::vector<int> heights,
                                        std::function<void()> onComplete)
{
    // heights holds one entry per tile boundary, so it must be segments + 1.
    // Bad input completes immediately so the caller's turn flow never stalls.
    if (!unit || segments.empty() || heights.size() != segments.size() + 1)
    {
        m_unit = nullptr;
        if (onComplete)
            onComplete();
        return;
    }

    m_unit = unit;
    m_segments = std::move(segments);
    m_heights = std::move(heights);
    m_index = 0;
    m_segmentElapsed = 0.0f;
    m_onComplete = std::move(onComplete);
}

float MovementAnimationController::currentSegmentDuration() const
{
    const MoveSegment &segment = currentSegment();
    switch (segment.kind)
    {
    case MoveSegmentKind::WalkFlat:
        return std::max(0.0001f, Tuning::Movement::kWalkDuration);
    case MoveSegmentKind::Climb:
    case MoveSegmentKind::GapJump:
    {
        // Air time grows with the height difference.
        const float perLevel = static_cast<float>(std::abs(toHeight() - fromHeight())) *
                               Tuning::Movement::kHopDurationPerLevel;
        return std::max(0.0001f, Tuning::Movement::kHopDuration + perLevel);
    }
    case MoveSegmentKind::Drop:
    {
        // Taller drops take longer to fall.
        const float perLevel = static_cast<float>(std::abs(toHeight() - fromHeight())) *
                               Tuning::Movement::kDropDurationPerLevel;
        return std::max(0.0001f,
                        Tuning::Movement::kDropBaseDuration + perLevel);
    }
    }
    return std::max(0.0001f, Tuning::Movement::kWalkDuration);
}

float MovementAnimationController::segmentProgress() const
{
    // Normalized 0..1 progress through the current segment.
    return std::clamp(m_segmentElapsed / currentSegmentDuration(), 0.0f, 1.0f);
}

void MovementAnimationController::update(float dt)
{
    if (!isAnimating())
        return;

    m_segmentElapsed += std::max(dt, 0.0f);

    // Carry leftover time into the next segment so a long frame doesn't
    // stretch the path.
    while (m_index < m_segments.size() &&
           m_segmentElapsed >= currentSegmentDuration())
    {
        m_segmentElapsed -= currentSegmentDuration();
        ++m_index;
    }

    if (m_index >= m_segments.size())
        finish();
}

Vec2f MovementAnimationController::getVisualTilePos() const
{
    if (m_segments.empty())
        return Vec2f{0.0f, 0.0f};

    // Idle or finished: rest on the last tile of the path.
    if (!isAnimating() || m_index >= m_segments.size())
    {
        const Vec2i &last = m_segments.back().to;
        return Vec2f{static_cast<float>(last.x), static_cast<float>(last.y)};
    }

    // Horizontal travel is linear over the whole segment for every kind.
    const MoveSegment &segment = currentSegment();
    const float t = segmentProgress();

    return Vec2f{
        lerp(static_cast<float>(segment.from.x), static_cast<float>(segment.to.x), t),
        lerp(static_cast<float>(segment.from.y), static_cast<float>(segment.to.y), t),
    };
}

float MovementAnimationController::getVisualHeight() const
{
    if (m_segments.empty() || m_heights.empty())
        return 0.0f;

    if (!isAnimating() || m_index >= m_segments.size())
        return static_cast<float>(m_heights.back());

    const MoveSegment &segment = currentSegment();
    const float t = segmentProgress();
    const float y0 = static_cast<float>(fromHeight());
    const float y1 = static_cast<float>(toHeight());
    const float delta = y1 - y0;

    switch (segment.kind)
    {
    case MoveSegmentKind::WalkFlat:
        return y0;

    case MoveSegmentKind::Drop:
    {
        // Walk off the edge first, then fall with gravity. Never rises.
        const float span = std::max(0.0001f, 1.0f - Tuning::Movement::kDropXDelay);
        const float v = std::clamp((t - Tuning::Movement::kDropXDelay) / span,
                                   0.0f, 1.0f);
        return y0 + delta * std::pow(v, Tuning::Movement::kDropEaseExponent);
    }

    case MoveSegmentKind::Climb:
    case MoveSegmentKind::GapJump:
        // No arc here: the sprite animation owns the hop. The controller only
        // carries the unit along the straight path between the two heights.
        return lerp(y0, y1, t);
    }

    return y0;
}

float MovementAnimationController::getCameraHeight() const
{
    if (m_segments.empty() || m_heights.empty())
        return 0.0f;

    if (!isAnimating() || m_index >= m_segments.size())
        return static_cast<float>(m_heights.back());

    // Smooth straight lerp between the two heights, so the camera never
    // follows drop gravity or any sprite-side hop motion.
    return lerp(static_cast<float>(fromHeight()), static_cast<float>(toHeight()),
                segmentProgress());
}

void MovementAnimationController::finish()
{
    std::function<void()> callback = std::move(m_onComplete);
    m_unit = nullptr;
    // Keep the final segments/heights so getVisual*() still report the landing
    // state after completion (the next begin() replaces them). isAnimating()
    // gates playback, so this does not keep the unit "animating".
    m_index = m_segments.size();
    m_segmentElapsed = 0.0f;
    m_onComplete = nullptr;

    // Called last: the callback may start a new animation via begin().
    if (callback)
        callback();
}