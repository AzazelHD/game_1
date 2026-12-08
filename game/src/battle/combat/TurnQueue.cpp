#include "battle/combat/TurnQueue.h"
#include "battle/unit/Unit.h"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <unordered_set>

// ---------------------------------------------------------------------------
// helpers
// ---------------------------------------------------------------------------

static void sortTimeline(std::vector<TurnEntry> &timeline)
{
    std::sort(timeline.begin(), timeline.end(),
              [](const TurnEntry &a, const TurnEntry &b)
              {
                  return a.timeUntilTurn < b.timeUntilTurn;
              });
}

// Shift all entries so the front is at 0.
// This keeps timeUntilTurn values small and avoids float drift over long battles.
static void normalise(std::vector<TurnEntry> &timeline)
{
    if (timeline.empty())
        return;
    const float offset = timeline.front().timeUntilTurn;
    if (offset == 0.f)
        return;
    for (auto &e : timeline)
        e.timeUntilTurn -= offset;
}

// ---------------------------------------------------------------------------
// public
// ---------------------------------------------------------------------------

float TurnQueue::scaledCost(float baseCost, int speed)
{
    assert(speed > 0);
    return baseCost / static_cast<float>(speed);
}

float TurnQueue::turnCostFor(const Unit &unit)
{
    float baseCost;
    if (unit.hasMoved() && unit.hasActed())
        baseCost = BASE_MOVE_AND_ACTION_COST;
    else if (unit.hasActed())
        baseCost = BASE_ACTION_COST;
    else if (unit.hasMoved())
        baseCost = BASE_MOVE_COST;
    else
        baseCost = BASE_WAIT_COST;

    return scaledCost(baseCost, unit.getSpeed());
}

void TurnQueue::init(std::vector<Unit *> units)
{
    m_timeline.clear();
    m_preview.clear();

    // Insert every unit with a full-turn cost as their initial delay.
    // A small index-based offset breaks ties between equal-speed units
    // deterministically (first in the list goes first).
    for (std::size_t i = 0; i < units.size(); ++i)
    {
        Unit *u = units[i];
        float time = scaledCost(BASE_MOVE_AND_ACTION_COST, u->getSpeed()) +
                     static_cast<float>(i) * 0.001f;

        m_timeline.push_back({u, time});
    }

    sortTimeline(m_timeline);
    normalise(m_timeline);
    rebuildPreview();
}

void TurnQueue::forceNext(Unit *unit)
{
    auto it = std::find_if(m_timeline.begin(), m_timeline.end(),
                           [unit](const TurnEntry &e) { return e.unit == unit; });
    if (it == m_timeline.end() || it == m_timeline.begin())
        return;

    // Lift the unit out and put it at the head, taking the current front's
    // time slot. Everyone else keeps its own time and relative order, and
    // normalise() leaves the head (and the tied old front) at 0 — no clock is
    // rewound or fast-forwarded, so this grants exactly one turn up front and
    // the timeline afterwards is the undistorted one.
    TurnEntry forced = *it;
    m_timeline.erase(it);

    forced.timeUntilTurn = m_timeline.empty() ? 0.f : m_timeline.front().timeUntilTurn;
    m_timeline.insert(m_timeline.begin(), forced);

    // Deliberately no sortTimeline(): the point is to override the time order.
    normalise(m_timeline);
    rebuildPreview();
}

Unit *TurnQueue::getCurrentUnit() const
{
    // Empty timeline is a legitimate state: the queue exists from
    // BattleSession::init({}) until startCombatPhase() seeds it (and after
    // every unit is removed). Every caller already handles nullptr, so this
    // is a normal answer, not a programming error.
    if (m_timeline.empty())
        return nullptr;
    return m_timeline.front().unit;
}

void TurnQueue::advance(float timeCost)
{
    assert(!m_timeline.empty());
    assert(timeCost > 0.f);

    // Re-insert the current unit at the back of time.
    // Its new absolute time = 0 (current front) + timeCost,
    // but after normalise() the front will be 0 again anyway,
    // so we just store timeCost as the raw value before normalising.
    TurnEntry acted = m_timeline.front();
    acted.timeUntilTurn = timeCost; // relative to current time (which is 0)

    m_timeline.erase(m_timeline.begin()); // pop front
    m_timeline.push_back(acted);          // push to back (unsorted position)

    sortTimeline(m_timeline); // re-sort
    normalise(m_timeline);    // keep front at 0
    rebuildPreview();
}

const std::vector<TurnEntry> &TurnQueue::getPreview() const
{
    return m_preview;
}

std::vector<TurnQueue::SnapshotEntry> TurnQueue::snapshot(const std::vector<Unit *> &units) const
{
    std::vector<SnapshotEntry> result;
    result.reserve(m_timeline.size());
    for (const TurnEntry &entry : m_timeline)
    {
        const auto unit = std::find(units.begin(), units.end(), entry.unit);
        assert(unit != units.end());
        if (unit == units.end())
            return {};
        result.push_back({static_cast<std::size_t>(std::distance(units.begin(), unit)),
                          entry.timeUntilTurn});
    }
    return result;
}

bool TurnQueue::restore(const std::vector<Unit *> &units, const std::vector<SnapshotEntry> &timeline)
{
    if (!timeline.empty() && timeline.front().timeUntilTurn != 0.0f)
        return false;

    std::unordered_set<std::size_t> seen;
    std::vector<TurnEntry> restored;
    restored.reserve(timeline.size());
    for (std::size_t i = 0; i < timeline.size(); ++i)
    {
        const SnapshotEntry &entry = timeline[i];
        if (entry.unitIndex >= units.size() || !std::isfinite(entry.timeUntilTurn) ||
            entry.timeUntilTurn < 0.0f || !seen.insert(entry.unitIndex).second)
            return false;
        if (i > 0 && entry.timeUntilTurn < timeline[i - 1].timeUntilTurn)
            return false;
        restored.push_back({units[entry.unitIndex], entry.timeUntilTurn});
    }
    m_timeline = std::move(restored);
    rebuildPreview();
    return true;
}

// ---------------------------------------------------------------------------
// private
// ---------------------------------------------------------------------------

void TurnQueue::rebuildPreview()
{
    m_preview.clear();
    m_preview.reserve(PREVIEW_SIZE);

    // Work on a local copy so we don't mutate m_timeline.
    std::vector<TurnEntry> sim = m_timeline;

    while (static_cast<int>(m_preview.size()) < PREVIEW_SIZE)
    {
        if (sim.empty())
            break;

        // Front of the sim is the next unit to act.
        m_preview.push_back(sim.front());

        // Re-insert it with a full-cost delay (worst case assumption,
        // since we don't know what it will do in the future). This must match
        // init()'s opening cost, or the preview's spacing drifts away from the
        // real timeline's.
        TurnEntry next = sim.front();
        next.timeUntilTurn = scaledCost(BASE_MOVE_AND_ACTION_COST, next.unit->getSpeed());

        sim.erase(sim.begin());
        sim.push_back(next);
        sortTimeline(sim);
        normalise(sim);
    }
}

void TurnQueue::insert(Unit *unit, float timeOffset)
{
    m_timeline.push_back({unit, timeOffset});
    sortTimeline(m_timeline);
    normalise(m_timeline);
    rebuildPreview();
}

void TurnQueue::remove(Unit *unit)
{
    m_timeline.erase(
        std::remove_if(m_timeline.begin(), m_timeline.end(),
                       [unit](const TurnEntry &e)
                       { return e.unit == unit; }),
        m_timeline.end());

    normalise(m_timeline);
    rebuildPreview();
}
