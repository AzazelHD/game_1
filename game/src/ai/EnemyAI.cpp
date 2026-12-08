#include "ai/EnemyAI.h"

#include "battle/map/AttackRange.h"
#include "battle/map/BattleMap.h"
#include "battle/map/Grid.h"
#include "battle/map/MovementRange.h"
#include "battle/unit/Unit.h"
#include "engine/core/Log.h"
#include "engine/math/MathUtils.h"

#include <algorithm>
#include <unordered_set>

namespace
{
    float evaluateTarget(const Unit &self, const Unit &target, const std::vector<Unit *> &allUnits)
    {
        const int distance = manhattanDistance(self.getPosition(), target.getPosition());
        const float hpPercent = static_cast<float>(target.getCurrentHp()) /
                                static_cast<float>(target.getMaxHp());
        float score = 100.0f / (static_cast<float>(distance) + 1.0f);
        score += 50.0f * (1.0f - hpPercent);
        if (target.getCurrentHp() <= self.getAttack())
            score += 80.0f;

        int allyFocus = 0;
        for (const Unit *ally : allUnits)
        {
            if (!ally || ally->isDead() || ally == &self || ally->getTeam() != self.getTeam())
                continue;
            if (manhattanDistance(ally->getPosition(), target.getPosition()) <= ally->getAtkRange())
                ++allyFocus;
        }
        return score + static_cast<float>(allyFocus) * 20.0f;
    }

    Unit *findBestTarget(const Unit &self, const std::vector<Unit *> &allUnits,
                         const std::vector<Unit *> &candidates)
    {
        Unit *bestUnit = nullptr;
        float bestScore = -1.0f;
        for (Unit *candidate : candidates)
        {
            if (!candidate || candidate->isDead() || candidate->getTeam() == self.getTeam())
                continue;

            const float score = evaluateTarget(self, *candidate, allUnits);
            const Vec2i position = candidate->getPosition();
            const Vec2i bestPosition = bestUnit ? bestUnit->getPosition() : position;
            if (score > bestScore ||
                (score == bestScore && bestUnit &&
                 (position.y < bestPosition.y ||
                  (position.y == bestPosition.y && position.x < bestPosition.x))))
            {
                bestScore = score;
                bestUnit = candidate;
            }
        }
        return bestUnit;
    }

    Unit *findBestTarget(const Unit &self, const std::vector<Unit *> &allUnits)
    {
        return findBestTarget(self, allUnits, allUnits);
    }

    Vec2i bestTileToward(const Unit &unit,
                         const std::unordered_set<Vec2i, Vec2iHash> &reachable,
                         Vec2i targetPosition,
                         const std::vector<Unit *> &allUnits)
    {
        std::unordered_set<Vec2i, Vec2iHash> blocked;
        for (const Unit *other : allUnits)
            if (other && !other->isDead() && other != &unit)
                blocked.insert(other->getPosition());

        Vec2i best = unit.getPosition();
        int bestDistance = manhattanDistance(best, targetPosition);
        for (const Vec2i &tile : reachable)
        {
            if (blocked.count(tile))
                continue;

            const int distance = manhattanDistance(tile, targetPosition);
            if (distance < bestDistance ||
                (distance == bestDistance && best != unit.getPosition() &&
                 (tile.x < best.x || (tile.x == best.x && tile.y < best.y))))
            {
                bestDistance = distance;
                best = tile;
            }
        }
        return best;
    }
}

EnemyAI::EnemyTurnPlan EnemyAI::planTurn(Unit &unit, Grid &grid, const BattleMap &battleMap,
                                         const std::vector<Unit *> &allUnits,
                                         const SkillData *basicAttack)
{
    EnemyTurnPlan plan;
    if (unit.isDead() || (unit.hasMoved() && unit.hasActed()))
        return plan;

    plan.target = findBestTarget(unit, allUnits);
    if (!plan.target)
        return plan;

    const SkillData defaultBasic = SkillData::makeBasicAttack();
    if (!basicAttack)
        basicAttack = &defaultBasic;
    const RangeRule attackRule = basicAttack->toRangeRuleFor(unit.getAtkRange(), unit.getJump());

    if (!unit.hasActed())
    {
        if (AttackRange::canTarget(grid, battleMap, unit.getPosition(), plan.target->getPosition(), attackRule))
        {
            plan.action = EnemyTurnPlan::Action::BasicAttack;
            return plan;
        }

        std::vector<Unit *> attackable;
        for (Unit *candidate : allUnits)
            if (candidate && !candidate->isDead() && candidate->getTeam() != unit.getTeam() &&
                AttackRange::canTarget(grid, battleMap, unit.getPosition(), candidate->getPosition(), attackRule))
                attackable.push_back(candidate);
        if (Unit *target = findBestTarget(unit, allUnits, attackable))
        {
            plan.target = target;
            plan.action = EnemyTurnPlan::Action::BasicAttack;
            return plan;
        }
    }

    if (unit.hasMoved())
        return plan;

    const auto reachable = MovementRange::compute(
        grid, battleMap, unit.getPosition(), unit.getMoveRangeLeft(), unit.getTeam(), allUnits,
        unit.getJump(), MovementRangeOptions{
                            .ignoreUnitCollisionAlongPath =
                                unit.hasGearSpecialEffect(GearSpecialEffect::TeleportMovement)});
    const Vec2i destination = bestTileToward(unit, reachable.reachable, plan.target->getPosition(), allUnits);
    if (destination == unit.getPosition())
        return plan;

    plan.wantsToMove = true;
    plan.destination = destination;

    if (!unit.hasActed())
    {
        Unit movedUnit = unit;
        movedUnit.setPosition(destination);
        std::vector<Unit *> movedUnits = allUnits;
        std::replace(movedUnits.begin(), movedUnits.end(), &unit, &movedUnit);

        std::vector<Unit *> attackable;
        for (Unit *candidate : movedUnits)
            if (candidate && !candidate->isDead() && candidate->getTeam() != unit.getTeam() &&
                AttackRange::canTarget(grid, battleMap, destination, candidate->getPosition(), attackRule))
                attackable.push_back(candidate);
        if (Unit *target = findBestTarget(movedUnit, movedUnits, attackable))
        {
            plan.target = target;
            plan.action = EnemyTurnPlan::Action::BasicAttack;
        }
    }

    return plan;
}

EnemyAttackResult EnemyAI::resolveAttack(Unit &unit, Unit *target, const Grid &grid, const BattleMap &battleMap,
                                         const std::vector<Unit *> &allUnits,
                                         const SkillData &basicAttack)
{
    EnemyAttackResult result;
    if (unit.isDead() || unit.hasActed())
        return result;

    if (!target || std::find(allUnits.begin(), allUnits.end(), target) == allUnits.end() ||
        target->isDead() || target->getTeam() == unit.getTeam())
        return result;

    const RangeRule rule = basicAttack.toRangeRuleFor(unit.getAtkRange(), unit.getJump());
    if (!AttackRange::canTarget(grid, battleMap, unit.getPosition(), target->getPosition(), rule))
    {
        LOG_INFO("EnemyAI", "%s out of range; cannot attack %s (range %d)",
                 unit.getName().c_str(), target->getName().c_str(), unit.getAtkRange());
        return result;
    }

    const Vec2i delta = target->getPosition() - unit.getPosition();
    if (delta.x != 0 || delta.y != 0)
        unit.setFacing(isoDirectionForTileDelta(delta));

    HitContext context = CombatSystem::hitContextFor(basicAttack, unit, *target);
    CombatSystem::applyTileBonuses(context, battleMap);
    result.result = CombatSystem::resolve(context);
    result.target = target;
    result.attacked = true;
    unit.setMajorAction(MajorAction::Attack);

    if (result.result.hit)
        LOG_INFO("EnemyAI", "%s attacks %s for %d damage! (HP: %d/%d)",
                 unit.getName().c_str(), target->getName().c_str(),
                 result.result.damage, target->getCurrentHp(), target->getMaxHp());
    else
        LOG_INFO("EnemyAI", "%s misses %s", unit.getName().c_str(), target->getName().c_str());

    return result;
}

void EnemyAI::takeTurn(Unit &unit, Grid &grid, const BattleMap &battleMap, std::vector<Unit *> &allUnits,
                       const SkillData &basicAttack)
{
    if (unit.hasMoved() && unit.hasActed())
        return;

    const EnemyTurnPlan plan = planTurn(unit, grid, battleMap, allUnits, &basicAttack);
    if (!plan.target)
        return;

    if (!unit.hasMoved() && plan.wantsToMove && plan.destination != unit.getPosition())
    {
        const Vec2i from = unit.getPosition();
        const Vec2i delta = plan.destination - from;
        grid.getTile(from).occupied = false;
        unit.setPosition(plan.destination);
        grid.getTile(plan.destination).occupied = true;
        unit.exhaustMovement();
        if (delta.x != 0 || delta.y != 0)
            unit.setFacing(isoDirectionForTileDelta(delta));
        LOG_INFO("EnemyAI", "%s moves to (%d,%d)", unit.getName().c_str(),
                 plan.destination.x, plan.destination.y);
    }

    if (plan.action != EnemyTurnPlan::Action::BasicAttack)
        return;

    const EnemyAttackResult attack = resolveAttack(unit, plan.target, grid, battleMap, allUnits, basicAttack);
    if (attack.attacked && attack.result.hit && attack.target)
        attack.target->takeDamage(attack.result.damage);
}

int EnemyAI::chooseAction(const Unit &unit, const Grid &grid, const BattleMap &battleMap,
                          std::vector<Unit *> &allUnits, const SkillData &basicAttack)
{
    Unit *target = findBestTarget(unit, allUnits);
    if (!target)
        return 2;

    const RangeRule rule = basicAttack.toRangeRuleFor(unit.getAtkRange(), unit.getJump());
    if (AttackRange::canTarget(grid, battleMap, unit.getPosition(), target->getPosition(), rule))
        return 1;
    if (!unit.hasMoved())
        return 0;
    return 2;
}

Unit *EnemyAI::chooseTarget(const Unit &unit, std::vector<Unit *> &allUnits)
{
    return findBestTarget(unit, allUnits);
}
