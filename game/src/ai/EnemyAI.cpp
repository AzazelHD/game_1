#include "ai/EnemyAI.h"
#include "battle/map/Grid.h"
#include "battle/unit/Unit.h"
#include "battle/map/BattleMap.h"
#include "battle/map/MovementRange.h"
#include "battle/map/AttackRange.h"
#include "battle/combat/CombatSystem.h"
#include "battle/combat/SkillEffects.h"
#include "engine/core/Log.h"
#include "engine/math/Vec2.h"
#include "engine/math/MathUtils.h"

#include <vector>
#include <algorithm>
#include <cstdint>
#include <limits>
#include <unordered_set>

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------

namespace
{
    std::int64_t offensiveTargetScore(const Unit &caster, const Unit &defender,
                                      const SkillData &skill, const BattleMap &battleMap)
    {
        HitContext ctx = CombatSystem::hitContextFor(skill, caster, defender);
        CombatSystem::applyTileBonuses(ctx, battleMap);
        const CombatResult result = CombatSystem::preview(ctx);
        if (skill_effects::hasEffect(skill, SkillEffectType::Ko))
            return static_cast<std::int64_t>(defender.getCurrentHp()) * static_cast<int>(result.hitChance);
        std::int64_t healing = 0;
        if (skill.healRecipient == HealRecipient::Target &&
            skill_effects::hasEffect(skill, SkillEffectType::Heal))
        {
            int hpAfter = defender.getCurrentHp();
            if (skill_effects::hasEffect(skill, SkillEffectType::Damage))
                hpAfter = result.absorbed ? hpAfter + std::min(result.damage, defender.getMaxHp() - hpAfter)
                                          : std::max(0, hpAfter - result.damage);
            if (hpAfter > 0)
                healing = static_cast<std::int64_t>(
                              std::min(skill_effects::computeHealAmount(ctx), defender.getMaxHp() - hpAfter)) *
                          static_cast<int>(result.hitChance);
        }
        if (!skill_effects::hasEffect(skill, SkillEffectType::Damage))
        {
            int chance = 0;
            if (!skill.statKey.empty() && skill.statAmount < 0 && skill.buffTurns > 0 &&
                defender.activeStatMod(skill_effects::statKindFromKey(skill.statKey)) > skill.statAmount)
                chance = 100;
            for (const StatusEffectApply &status : skill.statuses)
                if (statusInfo(status.type).harmful && status.turns > 0 &&
                    (status.turns > defender.statusTurns(status.type) ||
                     (statusInfo(status.type).stacks && status.damagePerTick > 0)))
                    chance = std::max(chance, std::clamp(status.chance, 0, 100));
            return static_cast<std::int64_t>(result.hitChance) * chance / 100 - healing;
        }
        const int effective = result.absorbed
                                  ? std::min(result.damage, defender.getMaxHp() - defender.getCurrentHp())
                                  : std::min(result.damage, defender.getCurrentHp());
        const std::int64_t damage = static_cast<std::int64_t>(effective) * static_cast<int>(result.hitChance);
        std::int64_t score = (result.absorbed ? -damage : damage) - healing;
        if (!result.absorbed && result.damage >= defender.getCurrentHp())
            return score;
        const int hitChance = static_cast<int>(result.hitChance);
        if (!skill.statKey.empty() && skill.buffTurns > 0 &&
            (skill_effects::hasEffect(skill, SkillEffectType::Buff) ||
             skill_effects::hasEffect(skill, SkillEffectType::Debuff)))
        {
            const int current = defender.activeStatMod(skill_effects::statKindFromKey(skill.statKey));
            if (skill.statAmount < 0 && current > skill.statAmount)
                score += hitChance;
            else if (skill.statAmount > 0 && current < skill.statAmount)
                score -= hitChance;
        }
        for (const StatusEffectApply &status : skill.statuses)
        {
            const StatusInfo &info = statusInfo(status.type);
            if (status.turns <= 0 ||
                (status.turns <= defender.statusTurns(status.type) &&
                 !(info.breaksOnDamage && result.damage > 0) &&
                 !(info.stacks && status.damagePerTick > 0)))
                continue;
            const auto value = static_cast<std::int64_t>(hitChance) * std::clamp(status.chance, 0, 100) / 100;
            score += info.harmful ? value : -value;
        }
        return score;
    }

    std::int64_t offensiveSkillScore(const Unit &caster, const Unit &target, const SkillData &skill,
                                     Vec2i center, const Grid &grid, const BattleMap &battleMap,
                                     const std::vector<Unit *> &units)
    {
        const bool healsCaster = skill.healRecipient == HealRecipient::Caster &&
                                 skill_effects::hasEffect(skill, SkillEffectType::Heal);
        const auto expectedCasterHealing = [&](const Unit &affected)
        {
            HitContext ctx = CombatSystem::hitContextFor(skill, caster, affected);
            CombatSystem::applyTileBonuses(ctx, battleMap);
            return static_cast<std::int64_t>(skill_effects::computeHealAmount(ctx)) *
                   static_cast<int>(CombatSystem::preview(ctx).hitChance);
        };
        const std::int64_t healingLimit =
            static_cast<std::int64_t>(caster.getMaxHp() - caster.getCurrentHp()) * 100;
        if (!skill.targetsAll() && skill.area <= 0)
            return offensiveTargetScore(caster, target, skill, battleMap) +
                   (healsCaster ? std::min(healingLimit, expectedCasterHealing(target)) : 0);
        const RangeRule rule = skill.toRangeRuleFor(caster.getAtkRange(), caster.getJump());
        const auto tiles = skill.targetsAll() ? std::unordered_set<Vec2i, Vec2iHash>{}
                                             : AttackRange::computeSplashTiles(grid, battleMap, center, rule);
        std::int64_t score = 0;
        std::int64_t casterHealing = 0;
        for (const Unit *affected : units)
        {
            if (!affected || affected->isDead() ||
                (skill.targetAllEnemies && affected->getTeam() == caster.getTeam()) ||
                (!skill.targetsAll() && !tiles.count(affected->getPosition())))
                continue;
            const auto value = offensiveTargetScore(caster, *affected, skill, battleMap);
            score += affected->getTeam() == caster.getTeam() ? -value : value;
            if (healsCaster)
                casterHealing = std::min(healingLimit, casterHealing + expectedCasterHealing(*affected));
        }
        return score + casterHealing;
    }

    bool usefulBuff(const SkillData &skill, const Unit &affected)
    {
        if (skill_effects::hasEffect(skill, SkillEffectType::Buff) &&
            !skill.statKey.empty() && skill.statAmount > 0 && skill.buffTurns > 0 &&
            affected.activeStatMod(skill_effects::statKindFromKey(skill.statKey)) < skill.statAmount)
            return true;
        return std::any_of(skill.statuses.begin(), skill.statuses.end(),
                           [&affected](const StatusEffectApply &status)
                           { return status.chance > 0 && status.turns > affected.statusTurns(status.type); });
    }

    std::int64_t multiTargetBuffScore(const Unit &caster, const SkillData &skill, Vec2i center,
                                      const Grid &grid, const BattleMap &battleMap,
                                      const std::vector<Unit *> &units)
    {
        const RangeRule rule = skill.toRangeRuleFor(caster.getAtkRange(), caster.getJump());
        const auto tiles = skill.targetsAll() ? std::unordered_set<Vec2i, Vec2iHash>{}
                                             : AttackRange::computeSplashTiles(grid, battleMap, center, rule);
        std::int64_t utility = 0;
        for (const Unit *affected : units)
            if (affected && !affected->isDead() &&
                (skill.targetsAll() || tiles.count(affected->getPosition())) && usefulBuff(skill, *affected))
                utility += affected->getTeam() == caster.getTeam() ? 1 : -1;
        return utility;
    }

    std::int64_t multiTargetHealingScore(const Unit &caster, const SkillData &skill, Vec2i center,
                                         const Grid &grid, const BattleMap &battleMap,
                                         const std::vector<Unit *> &units)
    {
        const RangeRule rule = skill.toRangeRuleFor(caster.getAtkRange(), caster.getJump());
        const auto tiles = skill.targetsAll() ? std::unordered_set<Vec2i, Vec2iHash>{}
                                             : AttackRange::computeSplashTiles(grid, battleMap, center, rule);
        std::int64_t healing = 0;
        for (const Unit *affected : units)
        {
            if (!affected || affected->isDead() ||
                (!skill.targetsAll() && !tiles.count(affected->getPosition())))
                continue;
            const int amount = std::min(affected->getMaxHp() - affected->getCurrentHp(),
                                        skill_effects::computeHealAmount(CombatSystem::hitContextFor(skill, caster, *affected)));
            healing += affected->getTeam() == caster.getTeam() ? amount : -amount;
        }
        return healing;
    }

    std::int64_t healingScore(const Unit &caster, const Unit &target, const SkillData &skill,
                              Vec2i center, const Grid &grid, const BattleMap &battleMap,
                              const std::vector<Unit *> &units)
    {
        if (skill.targetsAll() || skill.area > 0)
            return multiTargetHealingScore(caster, skill, center, grid, battleMap, units) +
                   multiTargetBuffScore(caster, skill, center, grid, battleMap, units);
        return std::min(target.getMaxHp() - target.getCurrentHp(),
                        skill_effects::computeHealAmount(CombatSystem::hitContextFor(skill, caster, target))) +
               (usefulBuff(skill, target) ? 1 : 0);
    }

    // Scores a potential target based on multiple factors:
    // - Distance (closer = better)
    // - HP percentage (low HP = finish them)
    // - Kill potential (can we kill this turn?)
    // - Ally focus (how many allies are targeting this unit)
    float evaluateTarget(const Unit *self, const Unit *target, const std::vector<Unit *> &allUnits)
    {
        float score = 0.0f;

        // Distance: closer is better (inverse, max 100)
        const int dist = manhattanDistance(self->getPosition(), target->getPosition());
        score += 100.0f / (static_cast<float>(dist) + 1.0f);

        // Low HP priority: finish wounded enemies
        const float hpPercent = static_cast<float>(target->getCurrentHp()) / static_cast<float>(target->getMaxHp());
        score += 50.0f * (1.0f - hpPercent);

        // Execute priority: can we kill it this turn?
        if (target->getCurrentHp() <= self->getAttack())
            score += 80.0f;

        // Ally focus: count allies that can attack this target
        int allyFocus = 0;
        for (const Unit *u : allUnits)
        {
            if (!u || u->isDead())
                continue;
            if (u == self)
                continue;
            if (u->getTeam() != self->getTeam())
                continue;

            const int allyDist = manhattanDistance(u->getPosition(), target->getPosition());
            if (allyDist <= u->getAtkRange())
                allyFocus++;
        }
        score += static_cast<float>(allyFocus) * 20.0f;

        return score;
    }

    // Returns the best enemy target for this unit, or nullptr if none.
    // Uses scoring system: closest + low HP + kill potential + ally focus.
    Unit *findBestTarget(const Unit &self, const std::vector<Unit *> &allUnits,
                         const std::vector<Unit *> &candidates)
    {
        Unit *bestUnit = nullptr;
        float bestScore = -1.0f;

        for (Unit *u : candidates)
        {
            if (!u || u->isDead())
                continue;
            if (u->getTeam() == self.getTeam())
                continue; // Don't target allies

            const float score = evaluateTarget(&self, u, allUnits);
            const Vec2i pos = u->getPosition();
            const Vec2i bestPos = bestUnit ? bestUnit->getPosition() : pos;
            if (score > bestScore ||
                (score == bestScore && bestUnit &&
                 (pos.y < bestPos.y || (pos.y == bestPos.y && pos.x < bestPos.x))))
            {
                bestScore = score;
                bestUnit = u;
            }
        }

        return bestUnit;
    }

    Unit *findBestTarget(const Unit &self, const std::vector<Unit *> &allUnits)
    {
        return findBestTarget(self, allUnits, allUnits);
    }

    // Among the reachable tiles, find the one that is closest (Manhattan) to
    // the target position.  Prefers the unit's current position as a fallback
    // so the unit always ends up somewhere valid even when the set is empty.
    Vec2i bestTileToward(const Unit &unit,
                         const std::unordered_set<Vec2i, Vec2iHash> &reachable,
                         Vec2i targetPos,
                         const Grid &grid,
                         const std::vector<Unit *> &allUnits)
    {
        // Build a set of positions occupied by OTHER living units so we do not
        // move into them.
        std::unordered_set<Vec2i, Vec2iHash> blocked;
        for (const Unit *u : allUnits)
        {
            if (!u || u->isDead())
                continue;
            if (u == &unit)
                continue;
            blocked.insert(u->getPosition());
        }

        Vec2i best = unit.getPosition(); // safe default: stay put
        int bestDist = manhattanDistance(unit.getPosition(), targetPos);

        for (const Vec2i &tile : reachable)
        {
            // Don't step into a tile another unit already occupies.
            if (blocked.count(tile))
                continue;

            const int d = manhattanDistance(tile, targetPos);
            if (d < bestDist ||
                (d == bestDist && best != unit.getPosition() &&
                 (tile.x < best.x || (tile.x == best.x && tile.y < best.y))))
            {
                bestDist = d;
                best = tile;
            }
        }
        return best;
    }
} // namespace

EnemyAI::EnemyTurnPlan EnemyAI::planTurn(Unit &unit, Grid &grid, const BattleMap &battleMap,
                                        std::vector<Unit *> &allUnits,
                                        const std::unordered_map<std::string, SkillData> *skills,
                                        const SkillData *basicAttack)
{
    EnemyTurnPlan plan;
    const SkillData defaultBasic = SkillData::makeBasicAttack();
    if (!basicAttack)
        basicAttack = &defaultBasic;

    if (unit.isDead() || (unit.hasMoved() && unit.hasActed()))
        return plan;

    plan.target = findBestTarget(unit, allUnits);
    if (!plan.target)
    {
        LOG_INFO("EnemyAI", "%s has no target – waiting", unit.getName().c_str());
        return plan;
    }

    auto findAreaCast = [&](const Unit &caster, std::vector<Unit *> &units, std::int64_t &bestScore)
    {
        int maxAreaRange = 0;
        bool hasAreaSkill = false;
        for (const std::string &id : caster.getSkillIds())
        {
            const auto it = skills->find(id);
            if (it != skills->end() && it->second.area > 0 && !it->second.targetsAll())
            {
                hasAreaSkill = true;
                maxAreaRange = std::max(maxAreaRange, it->second.range);
            }
        }
        if (!hasAreaSkill)
            return false;
        const Vec2i origin = caster.getPosition();
        const auto range = static_cast<std::int64_t>(maxAreaRange);
        const int minY = static_cast<int>(std::max<std::int64_t>(0, origin.y - range));
        const int maxY = static_cast<int>(std::min<std::int64_t>(grid.getHeight() - 1, origin.y + range));
        const int minX = static_cast<int>(std::max<std::int64_t>(0, origin.x - range));
        const int maxX = static_cast<int>(std::min<std::int64_t>(grid.getWidth() - 1, origin.x + range));
        Unit *bestTarget = nullptr;
        Vec2i bestCenter{};
        std::string bestSkillId;
        for (int y = minY; y <= maxY; ++y)
            for (int x = minX; x <= maxX; ++x)
            {
                const Vec2i center{x, y};
                for (Unit *target : units)
                {
                    const SkillData *skill = chooseOffensiveSkill(caster, target, grid, battleMap, units,
                                                                  *skills, *basicAttack, center);
                    if (!skill)
                        continue;
                    const auto score = offensiveSkillScore(caster, *target, *skill, center, grid, battleMap, units);
                    const Vec2i pos = target->getPosition();
                    const Vec2i bestPos = bestTarget ? bestTarget->getPosition() : pos;
                    if (score > bestScore ||
                        (score == bestScore && bestTarget && center == bestCenter &&
                         (pos.y < bestPos.y || (pos.y == bestPos.y && pos.x < bestPos.x))))
                    {
                        bestScore = score;
                        bestTarget = target;
                        bestCenter = center;
                        bestSkillId = skill->id;
                    }
                }
            }
        if (!bestTarget)
            return false;
        plan.target = bestTarget;
        plan.castCenter = bestCenter;
        plan.action = EnemyTurnPlan::Action::OffensiveSkill;
        plan.skillId = std::move(bestSkillId);
        return true;
    };

    if (skills && basicAttack && !unit.hasActed())
    {
        std::vector<std::pair<Vec2i, int>> destinations{{unit.getPosition(), 0}};
        if (!unit.hasMoved())
        {
            const auto reachable = MovementRange::compute(
                grid, battleMap, unit.getPosition(), unit.getMoveRangeLeft(), unit.getTeam(), allUnits,
                unit.getJump(), MovementRangeOptions{
                                    .ignoreUnitCollisionAlongPath = unit.hasGearSpecialEffect(GearSpecialEffect::TeleportMovement)});
            destinations.insert(destinations.end(), reachable.costs.begin(), reachable.costs.end());
        }
        std::sort(destinations.begin(), destinations.end(), [](const auto &a, const auto &b)
        {
            if (a.second != b.second)
                return a.second < b.second;
            return a.first.y != b.first.y ? a.first.y < b.first.y : a.first.x < b.first.x;
        });
        std::int64_t bestScore = 0;
        bool found = false;
        int healingRange = -1;
        int buffRange = -1;
        for (const std::string &id : unit.getSkillIds())
        {
            const auto it = skills->find(id);
            if (it != skills->end() && it->second.area > 0 && !it->second.targetsAll() &&
                skill_effects::isSupportive(it->second) &&
                skill_effects::hasEffect(it->second, SkillEffectType::Heal))
                healingRange = std::max(healingRange, it->second.range);
            if (it != skills->end() && it->second.area > 0 && !it->second.targetsAll() &&
                skill_effects::isSupportive(it->second) &&
                skill_effects::hasEffect(it->second, SkillEffectType::Buff))
                buffRange = std::max(buffRange, it->second.range);
        }
        for (const auto &[position, cost] : destinations)
        {
            (void)cost;
            Unit hypothetical = unit;
            hypothetical.setPosition(position);
            std::vector<Unit *> simulatedUnits = allUnits;
            std::replace(simulatedUnits.begin(), simulatedUnits.end(), &unit, &hypothetical);
            for (Unit *candidate : simulatedUnits)
            {
                if (!candidate || candidate->isDead() || candidate->getTeam() == unit.getTeam())
                    continue;
                const RangeRule basicRule = basicAttack->toRangeRuleFor(hypothetical.getAtkRange(), hypothetical.getJump());
                if (AttackRange::canTarget(grid, battleMap, position, candidate->getPosition(), basicRule))
                {
                    const std::int64_t score = offensiveTargetScore(hypothetical, *candidate, *basicAttack, battleMap);
                    const Vec2i candidatePos = candidate->getPosition();
                    const Vec2i bestPos = plan.target ? plan.target->getPosition() : candidatePos;
                    if (score > bestScore ||
                        (score == bestScore && found && plan.destination == position && !plan.castCenter &&
                         (candidatePos.y < bestPos.y || (candidatePos.y == bestPos.y && candidatePos.x < bestPos.x))))
                    {
                        bestScore = score;
                        plan.target = candidate;
                        plan.castCenter.reset();
                        plan.action = EnemyTurnPlan::Action::BasicAttack;
                        plan.skillId.clear();
                        plan.wantsToMove = position != unit.getPosition();
                        plan.destination = position;
                        found = true;
                    }
                }
                const SkillData *skill = chooseOffensiveSkill(hypothetical, candidate, grid, battleMap,
                                                              simulatedUnits, *skills, *basicAttack);
                if (!skill)
                    continue;
                const std::int64_t score = offensiveSkillScore(hypothetical, *candidate, *skill, candidate->getPosition(),
                                                                grid, battleMap, simulatedUnits);
                const Vec2i candidatePos = candidate->getPosition();
                const Vec2i bestPos = plan.target ? plan.target->getPosition() : candidatePos;
                if (score > bestScore ||
                    (score == bestScore && found && plan.destination == position && !plan.castCenter &&
                     (candidatePos.y < bestPos.y || (candidatePos.y == bestPos.y && candidatePos.x < bestPos.x))))
                {
                    bestScore = score;
                    plan.target = candidate;
                    plan.castCenter.reset();
                    plan.action = EnemyTurnPlan::Action::OffensiveSkill;
                    plan.skillId = skill->id;
                    plan.wantsToMove = position != unit.getPosition();
                    plan.destination = position;
                    found = true;
                }
            }
            if (findAreaCast(hypothetical, simulatedUnits, bestScore))
            {
                plan.wantsToMove = position != unit.getPosition();
                plan.destination = position;
                found = true;
            }
            for (Unit *ally : simulatedUnits)
            {
                const SkillData *heal = chooseHealingSkill(hypothetical, ally, grid, battleMap, simulatedUnits, *skills);
                if (!heal)
                    continue;
                const std::int64_t amount = healingScore(hypothetical, *ally, *heal, ally->getPosition(),
                                                         grid, battleMap, simulatedUnits);
                const std::int64_t score = amount * 100;
                const Vec2i allyPos = ally->getPosition();
                const Vec2i bestPos = plan.target == &unit ? position : (plan.target ? plan.target->getPosition() : allyPos);
                if (score > bestScore ||
                    (score == bestScore && found && plan.action == EnemyTurnPlan::Action::Heal &&
                     plan.destination == position && !plan.castCenter &&
                     (allyPos.y < bestPos.y || (allyPos.y == bestPos.y && allyPos.x < bestPos.x))))
                {
                    bestScore = score;
                    plan.target = ally == &hypothetical ? &unit : ally;
                    plan.castCenter.reset();
                    plan.action = EnemyTurnPlan::Action::Heal;
                    plan.skillId = heal->id;
                    plan.wantsToMove = position != unit.getPosition();
                    plan.destination = position;
                    found = true;
                }
            }
            if (healingRange >= 0)
            {
                const auto range = static_cast<std::int64_t>(healingRange);
                const int minY = static_cast<int>(std::max<std::int64_t>(0, position.y - range));
                const int maxY = static_cast<int>(std::min<std::int64_t>(grid.getHeight() - 1, position.y + range));
                const int minX = static_cast<int>(std::max<std::int64_t>(0, position.x - range));
                const int maxX = static_cast<int>(std::min<std::int64_t>(grid.getWidth() - 1, position.x + range));
                for (int y = minY; y <= maxY; ++y)
                    for (int x = minX; x <= maxX; ++x)
                    {
                        const Vec2i center{x, y};
                        for (Unit *ally : simulatedUnits)
                        {
                            const SkillData *heal = chooseHealingSkill(hypothetical, ally, grid, battleMap,
                                                                        simulatedUnits, *skills, center);
                            if (!heal)
                                continue;
                            const std::int64_t score = healingScore(hypothetical, *ally, *heal, center,
                                                                    grid, battleMap, simulatedUnits) * 100;
                            const Vec2i allyPos = ally->getPosition();
                            const Vec2i bestPos = plan.target == &unit ? position : (plan.target ? plan.target->getPosition() : allyPos);
                            if (score > bestScore ||
                                (score == bestScore && found && plan.action == EnemyTurnPlan::Action::Heal &&
                                 plan.destination == position && plan.castCenter == center &&
                                 (allyPos.y < bestPos.y || (allyPos.y == bestPos.y && allyPos.x < bestPos.x))))
                            {
                                bestScore = score;
                                plan.target = ally == &hypothetical ? &unit : ally;
                                plan.castCenter = center;
                                plan.action = EnemyTurnPlan::Action::Heal;
                                plan.skillId = heal->id;
                                plan.wantsToMove = position != unit.getPosition();
                                plan.destination = position;
                                found = true;
                            }
                        }
                    }
            }
            for (Unit *ally : simulatedUnits)
            {
                const SkillData *buff = chooseBuffSkill(hypothetical, ally, grid, battleMap, simulatedUnits, *skills);
                if (!buff)
                    continue;
                const std::int64_t score = (buff->targetsAll()
                    ? multiTargetBuffScore(hypothetical, *buff, ally->getPosition(), grid, battleMap, simulatedUnits)
                    : 1) * 100;
                const Vec2i allyPos = ally->getPosition();
                const Vec2i bestPos = plan.target == &unit ? position : (plan.target ? plan.target->getPosition() : allyPos);
                if (score > bestScore ||
                    (score == bestScore && found && plan.action == EnemyTurnPlan::Action::Buff &&
                     plan.destination == position && !plan.castCenter &&
                     (allyPos.y < bestPos.y || (allyPos.y == bestPos.y && allyPos.x < bestPos.x))))
                {
                    bestScore = score;
                    plan.target = ally == &hypothetical ? &unit : ally;
                    plan.castCenter.reset();
                    plan.action = EnemyTurnPlan::Action::Buff;
                    plan.skillId = buff->id;
                    plan.wantsToMove = position != unit.getPosition();
                    plan.destination = position;
                    found = true;
                }
            }
            if (buffRange >= 0)
            {
                const auto range = static_cast<std::int64_t>(buffRange);
                const int minY = static_cast<int>(std::max<std::int64_t>(0, position.y - range));
                const int maxY = static_cast<int>(std::min<std::int64_t>(grid.getHeight() - 1, position.y + range));
                const int minX = static_cast<int>(std::max<std::int64_t>(0, position.x - range));
                const int maxX = static_cast<int>(std::min<std::int64_t>(grid.getWidth() - 1, position.x + range));
                for (int y = minY; y <= maxY; ++y)
                    for (int x = minX; x <= maxX; ++x)
                    {
                        const Vec2i center{x, y};
                        for (Unit *ally : simulatedUnits)
                        {
                            const SkillData *buff = chooseBuffSkill(hypothetical, ally, grid, battleMap,
                                                                     simulatedUnits, *skills, center);
                            if (!buff)
                                continue;
                            const std::int64_t score = multiTargetBuffScore(hypothetical, *buff, center,
                                                                            grid, battleMap, simulatedUnits) * 100;
                            const Vec2i allyPos = ally->getPosition();
                            const Vec2i bestPos = plan.target == &unit ? position : (plan.target ? plan.target->getPosition() : allyPos);
                            if (score > bestScore ||
                                (score == bestScore && found && plan.action == EnemyTurnPlan::Action::Buff &&
                                 plan.destination == position && plan.castCenter == center &&
                                 (allyPos.y < bestPos.y || (allyPos.y == bestPos.y && allyPos.x < bestPos.x))))
                            {
                                bestScore = score;
                                plan.target = ally == &hypothetical ? &unit : ally;
                                plan.castCenter = center;
                                plan.action = EnemyTurnPlan::Action::Buff;
                                plan.skillId = buff->id;
                                plan.wantsToMove = position != unit.getPosition();
                                plan.destination = position;
                                found = true;
                            }
                        }
                    }
            }
        }
        if (found)
            return plan;
    }

    if (!unit.hasActed())
    {
        const SkillData &basic = *basicAttack;
        const RangeRule rule = basic.toRangeRuleFor(unit.getAtkRange(), unit.getJump());
        if (!AttackRange::canTarget(grid, battleMap, unit.getPosition(), plan.target->getPosition(), rule))
        {
            std::vector<Unit *> attackable;
            for (Unit *candidate : allUnits)
                if (candidate && !candidate->isDead() && candidate->getTeam() != unit.getTeam() &&
                    AttackRange::canTarget(grid, battleMap, unit.getPosition(), candidate->getPosition(), rule))
                    attackable.push_back(candidate);
            if (Unit *target = findBestTarget(unit, allUnits, attackable))
            {
                plan.target = target;
                return plan;
            }

        }
    }

    if (!unit.hasMoved())
    {
        const Vec2i startPos = unit.getPosition();
        const int moveRange = unit.getMoveRangeLeft();

        auto reachable = MovementRange::compute(grid, battleMap, startPos, moveRange,
                                                unit.getTeam(), allUnits, unit.getJump(),
                                                MovementRangeOptions{.ignoreUnitCollisionAlongPath = unit.hasGearSpecialEffect(GearSpecialEffect::TeleportMovement)});

        const Vec2i destPos = bestTileToward(unit, reachable.reachable, plan.target->getPosition(),
                                             grid, allUnits);

        bool destinationBlocked = false;
        for (const Unit *u : allUnits)
        {
            if (u && !u->isDead() && u != &unit && u->getPosition() == destPos)
            {
                destinationBlocked = true;
                break;
            }
        }

        if (destPos != startPos && !destinationBlocked)
        {
            plan.wantsToMove = true;
            plan.destination = destPos;
        }
    }

    return plan;
}

EnemyAttackResult EnemyAI::resolveAttack(Unit &unit, Unit *target, const Grid &grid, const BattleMap &battleMap,
                                        const std::vector<Unit *> &allUnits,
                                        const SkillData &basicAttack)
{
    EnemyAttackResult out;

    if (unit.isDead() || unit.hasActed())
        return out;

    if (!target || std::find(allUnits.begin(), allUnits.end(), target) == allUnits.end() ||
        target->isDead() || target->getTeam() == unit.getTeam())
    {
        // No strike rolled — leave hasActed() clear so the turn keeps its
        // move-only cost instead of paying for an attack that never happened.
        return out;
    }

    const RangeRule rule = basicAttack.toRangeRuleFor(unit.getAtkRange(), unit.getJump());
    if (AttackRange::canTarget(grid, battleMap, unit.getPosition(), target->getPosition(), rule))
    {
        const Vec2i delta = target->getPosition() - unit.getPosition();
        if (delta.x != 0 || delta.y != 0)
            unit.setFacing(isoDirectionForTileDelta(delta));

        HitContext ctx = CombatSystem::hitContextFor(basicAttack, unit, *target);
        CombatSystem::applyTileBonuses(ctx, battleMap);
        out.result = CombatSystem::resolve(ctx);
        out.target = target;
        out.attacked = true;
        // Only a rolled strike counts as the turn's action. Marking it here —
        // and not on the no-target/out-of-range paths above — keeps a move-only
        // enemy turn at move cost instead of move+action cost.
        unit.setMajorAction(MajorAction::Attack);

        if (out.result.hit)
        {
            LOG_INFO("EnemyAI", "%s attacks %s for %d damage! (HP: %d/%d)",
                     unit.getName().c_str(), target->getName().c_str(),
                     out.result.damage, target->getCurrentHp(), target->getMaxHp());
        }
        else
        {
            LOG_INFO("EnemyAI", "%s misses %s", unit.getName().c_str(), target->getName().c_str());
        }
    }
    else
    {
        LOG_INFO("EnemyAI", "%s out of range – cannot attack %s (range %d)",
                 unit.getName().c_str(), target->getName().c_str(), unit.getAtkRange());
    }
    return out;
}

void EnemyAI::takeTurn(Unit &unit, Grid &grid, const BattleMap &battleMap, std::vector<Unit *> &allUnits,
                       const SkillData &basicAttack)
{
    if (unit.hasMoved() && unit.hasActed())
        return;

    EnemyTurnPlan plan = planTurn(unit, grid, battleMap, allUnits, nullptr, &basicAttack);
    if (!plan.target)
        return;

    if (!unit.hasMoved())
    {
        if (plan.wantsToMove)
        {
            const Vec2i from = unit.getPosition();
            const Vec2i delta = plan.destination - from;
            grid.getTile(from).occupied = false;
            unit.setPosition(plan.destination);
            grid.getTile(plan.destination).occupied = true;
            if (delta.x != 0 || delta.y != 0)
                unit.setFacing(isoDirectionForTileDelta(delta));
            LOG_INFO("EnemyAI", "%s moves to (%d,%d)", unit.getName().c_str(), plan.destination.x, plan.destination.y);
        }
        unit.exhaustMovement();
    }

    // Sync/debug path: apply the roll immediately (the live battle path goes
    // through BattleState so it can pace + enqueue VFX).
    const EnemyAttackResult atk = resolveAttack(unit, plan.target, grid, battleMap, allUnits, basicAttack);
    if (atk.attacked && atk.result.hit && atk.target)
        atk.target->takeDamage(atk.result.damage);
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

const SkillData *EnemyAI::chooseOffensiveSkill(const Unit &unit, const Unit *target,
                                                const Grid &grid, const BattleMap &battleMap,
                                                const std::vector<Unit *> &units,
                                                const std::unordered_map<std::string, SkillData> &skills,
                                                const SkillData &basicAttack,
                                                std::optional<Vec2i> areaCenter)
{
    if (unit.isDead() || unit.hasActed() || !target ||
        std::find(units.begin(), units.end(), target) == units.end() || target->isDead() ||
        unit.getTeam() == target->getTeam())
        return nullptr;

    std::int64_t bestScore = 0;
    const RangeRule basicRule = basicAttack.toRangeRuleFor(unit.getAtkRange(), unit.getJump());
    if (AttackRange::canTarget(grid, battleMap, unit.getPosition(), target->getPosition(), basicRule))
        bestScore = offensiveTargetScore(unit, *target, basicAttack, battleMap);

    const SkillData *best = nullptr;
    for (const std::string &id : unit.getSkillIds())
    {
        const auto it = skills.find(id);
        if (it == skills.end())
            continue;
        const SkillData &skill = it->second;
        const bool pureDebuff = skill_effects::hasEffect(skill, SkillEffectType::Debuff) &&
                                !skill_effects::hasEffect(skill, SkillEffectType::Damage) &&
                                !skill_effects::hasEffect(skill, SkillEffectType::Ko);
        if (skill.isBasicAttack ||
            skill.mpCost < 0 || skill.mpCost > unit.getCurrentMp() ||
            skill_effects::isSupportive(skill) ||
            (!skill_effects::hasEffect(skill, SkillEffectType::Damage) &&
             !skill_effects::hasEffect(skill, SkillEffectType::Ko) && !pureDebuff) ||
            (pureDebuff && (skill_effects::hasEffect(skill, SkillEffectType::Buff) ||
                            (!skill.statKey.empty() && skill.statAmount > 0) ||
                            std::any_of(skill.statuses.begin(), skill.statuses.end(),
                                        [](const StatusEffectApply &status) { return !statusInfo(status.type).harmful; }))) ||
            (areaCenter && (skill.area <= 0 || skill.targetsAll())))
            continue;
        const RangeRule rule = skill.toRangeRuleFor(unit.getAtkRange(), unit.getJump());
        const Vec2i center = areaCenter.value_or(target->getPosition());
        if (!skill.targetsAll() &&
            !AttackRange::canTarget(grid, battleMap, unit.getPosition(), center, rule))
            continue;
        if (areaCenter)
        {
            bool friendlyCenter = false;
            for (const Unit *u : units)
                if (u && !u->isDead() && u->getTeam() == unit.getTeam() && u->getPosition() == center)
                    friendlyCenter = true;
            if (friendlyCenter)
                continue;
        }
        if (areaCenter)
        {
            const auto tiles = AttackRange::computeSplashTiles(grid, battleMap, center, rule);
            if (!tiles.count(target->getPosition()))
                continue;
        }
        const std::int64_t candidate = offensiveSkillScore(unit, *target, skill, center, grid, battleMap, units);
        if (candidate > bestScore || (best && candidate == bestScore && skill.id < best->id))
        {
            bestScore = candidate;
            best = &skill;
        }
    }
    return best;
}

const SkillData *EnemyAI::chooseHealingSkill(const Unit &unit, const Unit *target,
                                             const Grid &grid, const BattleMap &battleMap,
                                             const std::vector<Unit *> &units,
                                             const std::unordered_map<std::string, SkillData> &skills,
                                             std::optional<Vec2i> areaCenter)
{
    if (unit.isDead() || unit.hasActed() || !target ||
        std::find(units.begin(), units.end(), target) == units.end() || target->isDead() ||
        unit.getTeam() != target->getTeam())
        return nullptr;

    const SkillData *best = nullptr;
    std::int64_t bestHealing = 0;
    for (const std::string &id : unit.getSkillIds())
    {
        const auto it = skills.find(id);
        if (it == skills.end())
            continue;
        const SkillData &skill = it->second;
        if (!skill_effects::isSupportive(skill) ||
            !skill_effects::hasEffect(skill, SkillEffectType::Heal) ||
            (skill.targetsAll() && (!skill.targetAllUnits || areaCenter)) ||
            (!skill.targetsAll() && (areaCenter ? skill.area <= 0 : skill.area > 0)) || skill.mpCost < 0 ||
            skill.mpCost > unit.getCurrentMp() ||
            (!skill.statKey.empty() && skill.statAmount < 0) ||
            std::any_of(skill.statuses.begin(), skill.statuses.end(),
                        [](const StatusEffectApply &status) { return statusInfo(status.type).harmful; }))
            continue;
        if (target->getCurrentHp() >= target->getMaxHp() && !usefulBuff(skill, *target))
            continue;
        const RangeRule rule = skill.toRangeRuleFor(unit.getAtkRange(), unit.getJump());
        const Vec2i center = areaCenter.value_or(target->getPosition());
        if (!skill.targetsAll() && !AttackRange::canTarget(grid, battleMap, unit.getPosition(), center, rule))
            continue;
        if (areaCenter)
        {
            bool hostileCenter = false;
            for (const Unit *u : units)
                if (u && !u->isDead() && u->getTeam() != unit.getTeam() && u->getPosition() == center)
                    hostileCenter = true;
            if (hostileCenter)
                continue;
            const auto tiles = AttackRange::computeSplashTiles(grid, battleMap, center, rule);
            if (!tiles.count(target->getPosition()))
                continue;
        }
        const std::int64_t healing = healingScore(unit, *target, skill, center, grid, battleMap, units);
        if (healing > bestHealing || (best && healing == bestHealing && skill.id < best->id))
        {
            bestHealing = healing;
            best = &skill;
        }
    }
    return best;
}

const SkillData *EnemyAI::chooseBuffSkill(const Unit &unit, const Unit *target,
                                          const Grid &grid, const BattleMap &battleMap,
                                          const std::vector<Unit *> &units,
                                          const std::unordered_map<std::string, SkillData> &skills,
                                          std::optional<Vec2i> areaCenter)
{
    if (unit.isDead() || unit.hasActed() || !target ||
        std::find(units.begin(), units.end(), target) == units.end() || target->isDead() ||
        unit.getTeam() != target->getTeam())
        return nullptr;

    const SkillData *best = nullptr;
    std::int64_t bestUtility = 0;
    for (const std::string &id : unit.getSkillIds())
    {
        const auto it = skills.find(id);
        if (it == skills.end())
            continue;
        const SkillData &skill = it->second;
        if (!skill_effects::isSupportive(skill) ||
            !skill_effects::hasEffect(skill, SkillEffectType::Buff) ||
            skill_effects::hasEffect(skill, SkillEffectType::Heal) ||
            skill_effects::hasEffect(skill, SkillEffectType::Ko) ||
            (!skill.targetsAll() && (areaCenter ? skill.area <= 0 : skill.area > 0)) ||
            (skill.targetsAll() && (!skill.targetAllUnits || areaCenter)) || skill.mpCost < 0 ||
            skill.mpCost > unit.getCurrentMp() ||
            (!skill.statKey.empty() && skill.statAmount < 0) ||
            std::any_of(skill.statuses.begin(), skill.statuses.end(),
                        [](const StatusEffectApply &status) { return statusInfo(status.type).harmful; }))
            continue;
        const RangeRule rule = skill.toRangeRuleFor(unit.getAtkRange(), unit.getJump());
        const Vec2i center = areaCenter.value_or(target->getPosition());
        if (!skill.targetsAll() && !AttackRange::canTarget(grid, battleMap, unit.getPosition(), center, rule))
            continue;
        if (areaCenter)
        {
            bool hostileCenter = false;
            for (const Unit *u : units)
                if (u && !u->isDead() && u->getTeam() != unit.getTeam() && u->getPosition() == center)
                    hostileCenter = true;
            const auto tiles = AttackRange::computeSplashTiles(grid, battleMap, center, rule);
            if (hostileCenter || !tiles.count(target->getPosition()))
                continue;
        }
        const std::int64_t utility = skill.targetsAll() || areaCenter
                                         ? multiTargetBuffScore(unit, skill, center, grid, battleMap, units)
                                         : (usefulBuff(skill, *target) ? 1 : 0);
        if (utility > bestUtility || (best && utility == bestUtility && skill.id < best->id))
        {
            best = &skill;
            bestUtility = utility;
        }
    }
    return best;
}

const SkillData *EnemyAI::revalidatePlannedSkill(const EnemyTurnPlan &plan, const Unit &unit,
                                                 const Grid &grid, const BattleMap &battleMap,
                                                 const std::vector<Unit *> &units,
                                                 const std::unordered_map<std::string, SkillData> &skills,
                                                 const SkillData &basicAttack)
{
    const SkillData *skill = nullptr;
    switch (plan.action)
    {
    case EnemyTurnPlan::Action::OffensiveSkill:
        skill = chooseOffensiveSkill(unit, plan.target, grid, battleMap, units, skills, basicAttack, plan.castCenter);
        break;
    case EnemyTurnPlan::Action::Heal:
        skill = chooseHealingSkill(unit, plan.target, grid, battleMap, units, skills, plan.castCenter);
        break;
    case EnemyTurnPlan::Action::Buff:
        skill = chooseBuffSkill(unit, plan.target, grid, battleMap, units, skills, plan.castCenter);
        break;
    case EnemyTurnPlan::Action::Automatic:
    case EnemyTurnPlan::Action::BasicAttack:
        break;
    }
    return skill && skill->id == plan.skillId ? skill : nullptr;
}