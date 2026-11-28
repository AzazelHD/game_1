#include "battle/controllers/DeploymentPhaseController.h"

#include "battle/ui/UnitPanelWindow.h"

#include "engine/renderer/Camera.h"
#include "engine/input/Input.h"
#include "engine/input/KeyCode.h"
#include "engine/math/MathUtils.h"
#include "scenes/BattleState.h"
#include "battle/map/GameTile.h"
#include "battle/combat/TurnQueue.h"
#include "battle/unit/Unit.h"
#include "battle/unit/UnitFactory.h"
#include "battle/unit/UnitProgression.h"
#include "config/BattleCatalog.h"
#include "config/GameConstants.h"
#include "data/UnitLoader.h"
#include "engine/renderer/FontManager.h"
#include "battle/systems/BattleParticipantsBuilder.h"
#include "systems/PartyContext.h"
#include "ui/ActionId.h"
#include "ui/ConfirmDialogs.h"
#include "ui/UIEvent.h"
#include "ui/WindowId.h"
#include "ui/windows/UnitDetailWindow.h"

#include <climits>
#include <unordered_set>

void DeploymentPhaseController::initializeDeploymentPhase()
{
    BattleState::DeploymentContext ctx = m_owner.makeDeploymentContext();

    PartyContext &partyCtx = PartyContext::instance();
    partyCtx.ensureInitialized();

    std::unordered_set<Vec2i, Vec2iHash> spawnTiles;
    for (GameTile *tile : ctx.battleMap.playerSpawns)
    {
        if (tile)
            spawnTiles.insert(Vec2i{tile->col, tile->row});
    }

    static const std::vector<ForcedUnitRule> kNoForcedUnits;
    m_deployment.initialize(
        ctx.battleDefinition ? ctx.battleDefinition->maxUnits : 1,
        std::move(spawnTiles),
        partyCtx.party().memberIds(),
        partyCtx.roster(),
        ctx.battleDefinition ? ctx.battleDefinition->forcedUnits : kNoForcedUnits);

    if (!ctx.battleMap.playerSpawns.empty() && ctx.battleMap.playerSpawns.front())
    {
        ctx.cursor.setPosition(Vec2i{ctx.battleMap.playerSpawns.front()->col, ctx.battleMap.playerSpawns.front()->row});
    }

    syncDeploymentPreviewUnits();
    refreshDeploymentWindow();
    buildCarouselData();
}

void DeploymentPhaseController::autoDeployForTutorial()
{
    BattleState::DeploymentContext ctx = m_owner.makeDeploymentContext();
    if (ctx.flowPhase != BattleState::BattleFlowPhase::Deployment || !ctx.battleDefinition)
        return;

    // The opening tutorial duel has no deployment UI: drop the party straight
    // onto their spawn tiles, facing the nearest enemy, then start combat. The
    // facing picker (and its arrows/repurposed Esc) is deliberately skipped so
    // it is never taught before it is explained.
    for (GameTile *tile : ctx.battleMap.playerSpawns)
    {
        if (!tile || m_deployment.placedCount() >= m_deployment.maxUnits())
            break;

        const Vec2i pos{tile->col, tile->row};
        if (m_deployment.isOccupied(pos))
            continue;

        // Default the onboarding fight to the Debug Overlord so the tutorial
        // is a comfortable clear while it's being built/tested. Fall back to
        // the normal first-in-roster pick if the Overlord isn't in the party.
        int overlordId = -1;
        for (const DeploymentEntry &entry : m_deployment.partyEntries())
        {
            if (entry.templatePath == "assets/units/debug_overlord.json")
            {
                overlordId = entry.instanceId;
                break;
            }
        }
        const bool grabbedOverlord = overlordId >= 0 && m_deployment.grabUnit(overlordId);
        if (!grabbedOverlord && !m_deployment.grabSelected())
            break;

        const int instanceId = m_deployment.grabbedEntry()->instanceId;
        if (!m_deployment.placeGrabbed(pos))
        {
            m_deployment.releaseGrabbed();
            continue;
        }
        presetFacingTowardNearestEnemy(instanceId, pos);
    }

    startCombatPhase(true);
}

void DeploymentPhaseController::syncDeploymentPreviewUnits()
{
    BattleState::DeploymentContext ctx = m_owner.makeDeploymentContext();

    ctx.hoveredUnit = nullptr;
    ctx.inspectTargetUnit = nullptr;
    ctx.uiManager.popById(WindowId::BattleInspectMenu);

    for (Unit *u : m_deploymentPreviewUnits)
        delete u;
    m_deploymentPreviewUnits.clear();

    for (int y = 0; y < ctx.grid.getHeight(); ++y)
    {
        for (int x = 0; x < ctx.grid.getWidth(); ++x)
            ctx.grid.getTile(Vec2i{x, y}).occupied = false;
    }

    for (const DeploymentEntry &placed : m_deployment.deployed())
    {
        Unit *u = UnitFactory::createUnitFromJson(placed.templatePath, placed.position, 0);
        if (!u)
            continue;

        u->setFacing(placed.facing);
        m_deploymentPreviewUnits.push_back(u);
        if (ctx.grid.isValid(u->getPosition()))
            ctx.grid.getTile(u->getPosition()).occupied = true;
    }

    if (!ctx.battleDefinition)
        return;

    std::vector<GameTile *> enemySpawns;
    for (const auto &pair : ctx.battleMap.enemySpawnsByTeam)
    {
        for (GameTile *tile : pair.second)
            enemySpawns.push_back(tile);
    }

    std::size_t spawnIndex = 0;
    for (const EnemyDefinition &enemy : ctx.battleDefinition->enemies)
    {
        if (enemySpawns.empty())
            break;

        GameTile *tile = enemySpawns[spawnIndex % enemySpawns.size()];
        ++spawnIndex;
        if (!tile)
            continue;

        Vec2i pos{tile->col, tile->row};
        if (!ctx.grid.isValid(pos) || ctx.grid.getTile(pos).occupied)
            continue;

        Unit *u = UnitFactory::createUnitFromJson(enemy.templatePath, pos, enemy.team);
        if (!u)
            continue;

        m_deploymentPreviewUnits.push_back(u);
        ctx.grid.getTile(pos).occupied = true;
    }
}

void DeploymentPhaseController::refreshDeploymentWindow()
{
    if (!m_deploymentWindow)
        return;

    const DeploymentEntry *selected = m_deployment.selectedEntry();
    const DeploymentEntry *grabbed = m_deployment.grabbedEntry();
    m_deploymentWindow->setSelectedUnitLabel(selected ? loadUnitDisplayName(selected->templatePath) : std::string());
    m_deploymentWindow->setGrabbedState(grabbed != nullptr, grabbed ? loadUnitDisplayName(grabbed->templatePath) : std::string());
    m_deploymentWindow->setDeploymentStatus(m_deployment.placedCount(), m_deployment.maxUnits(), m_deployment.canStartBattle());
}

void DeploymentPhaseController::syncCursorToSelection()
{
    BattleState::DeploymentContext ctx = m_owner.makeDeploymentContext();
    if (m_deployment.hasGrabbedUnit())
        return;

    const DeploymentEntry *selected = m_deployment.selectedEntry();
    if (!selected)
        return;

    // Only deployed units have a place to jump to; an unplaced selection leaves
    // the cursor where the player left it.
    if (const DeploymentEntry *placed = m_deployment.deployedEntryFor(selected->instanceId))
        ctx.cursor.setPosition(placed->position);
}

void DeploymentPhaseController::buildCarouselData()
{
    PartyContext &partyContext = PartyContext::instance();
    partyContext.ensureInitialized();

    m_carouselData.clear();
    m_carouselData.reserve(m_deployment.partyEntries().size());
    for (const DeploymentEntry &entry : m_deployment.partyEntries())
    {
        RosterCarouselEntry item;
        const RosterUnit *rosterUnit = partyContext.roster().findById(entry.instanceId);

        if (rosterUnit)
            item.name = rosterUnit->customName;
        if (item.name.empty())
            item.name = loadUnitDisplayName(entry.templatePath);

        const UnitData templateData = UnitLoader::load(entry.templatePath);
        Unit previewUnit(templateData, getRaceData(templateData.race), getGenderData(templateData.gender),
                         Vec2i{0, 0});
        if (rosterUnit)
        {
            previewUnit.setResolvedEquipmentLoadout(
                partyContext.roster().resolveLoadout(*rosterUnit, partyContext.gearCatalog()));
            previewUnit.growToLevel(rosterUnit->level);
            previewUnit.importRosterProgression(rosterUnit->skillPoints, rosterUnit->skills);
            previewUnit.setExp(rosterUnit->exp);
        }
        item.level = previewUnit.getLevel();
        item.hp = previewUnit.getCurrentHp();
        item.maxHp = previewUnit.getMaxHp();
        item.mp = previewUnit.getCurrentMp();
        item.maxMp = previewUnit.getMaxMp();
        item.exp = previewUnit.getExp();
        item.expToNext = previewUnit.expToNextLevel();
        m_carouselData.push_back(std::move(item));
    }
}

void DeploymentPhaseController::feedRosterCarousel()
{
    BattleState::DeploymentContext ctx = m_owner.makeDeploymentContext();
    if (!ctx.unitPanelWindow)
        return;

    const std::vector<DeploymentEntry> &party = m_deployment.partyEntries();

    std::vector<RosterCarouselEntry> entries;
    entries.reserve(party.size());
    for (std::size_t i = 0; i < party.size(); ++i)
    {
        RosterCarouselEntry entry = i < m_carouselData.size() ? m_carouselData[i]
                                                              : RosterCarouselEntry{};
        bool placed = m_deployment.isUnitPlaced(party[i].instanceId);
        // A unit mid-way through the facing-choice step isn't fully deployed yet,
        // so its carousel sprite must not read as "already on the field".
        if (m_isChoosingFacing && party[i].instanceId == m_facingChoiceInstanceId)
            placed = false;
        entry.placed = placed;
        entries.push_back(std::move(entry));
    }

    // The centre is whatever the old preview card showed: the facing-choice
    // unit, the carried unit, or the selected roster entry.
    int centerIndex = 0;
    if (const DeploymentEntry *left = leftRailEntry())
    {
        for (std::size_t i = 0; i < party.size(); ++i)
        {
            if (party[i].instanceId == left->instanceId)
            {
                centerIndex = static_cast<int>(i);
                break;
            }
        }
    }

    ctx.unitPanelWindow->setRoster(std::move(entries), centerIndex);
}

DeploymentBriefing DeploymentPhaseController::buildBriefing() const
{
    DeploymentBriefing briefing;
    BattleState::DeploymentContext ctx = m_owner.makeDeploymentContext();
    if (!ctx.battleDefinition)
        return briefing;
    const BattleDefinition &definition = *ctx.battleDefinition;

    switch (definition.victoryRule.type)
    {
    case VictoryConditionType::KillAll:
        briefing.victory.push_back("Defeat all enemies");
        break;
    case VictoryConditionType::KillBoss:
        briefing.victory.push_back("Defeat the boss");
        break;
    case VictoryConditionType::SurviveTurns:
        briefing.victory.push_back("Survive " + std::to_string(definition.victoryRule.turnsToSurvive) + " turns");
        break;
    }

    switch (definition.defeatRule.type)
    {
    case DefeatConditionType::AllAlliesDead:
        briefing.defeat.push_back("All allies fall");
        break;
    case DefeatConditionType::CriticalUnitDied:
    {
        bool named = false;
        for (const DeploymentEntry &entry : m_deployment.deployed())
        {
            if (!entry.critical)
                continue;
            briefing.defeat.push_back(loadUnitDisplayName(entry.templatePath) + " falls");
            named = true;
        }
        if (!named)
            briefing.defeat.push_back("A key unit falls");
        break;
    }
    }
    return briefing;
}

void DeploymentPhaseController::startCombatPhase(bool enemyOpens)
{
    BattleState::DeploymentContext ctx = m_owner.makeDeploymentContext();

    if (ctx.flowPhase != BattleState::BattleFlowPhase::Deployment || !ctx.battleDefinition)
        return;

    ctx.hoveredUnit = nullptr;
    ctx.inspectTargetUnit = nullptr;
    ctx.uiManager.popById(WindowId::BattleInspectMenu);

    for (int y = 0; y < ctx.grid.getHeight(); ++y)
    {
        for (int x = 0; x < ctx.grid.getWidth(); ++x)
            ctx.grid.getTile(Vec2i{x, y}).occupied = false;
    }

    std::vector<UnitSpawn> spawns = BattleParticipantsBuilder::build(*ctx.battleDefinition, ctx.battleMap, m_deployment);
    if (spawns.empty())
        return;

    ctx.session.init(spawns, ctx.battleDefinition->victoryRule, ctx.battleDefinition->defeatRule);

    // Reorder the fresh queue before processCurrentTurn() below reads the front
    // of it — that call is what decides human-vs-enemy, so anything that wants a
    // different unit to open has to say so here, not after this function returns.
    //
    // Used by the tutorial: granting the enemy the opening turn lets it act
    // first, so the player learns which unit is theirs by watching the other one
    // move rather than by being told. Grant, don't delay — forceNext() only
    // reorders, touching no clocks, so after the granted turn the timeline is
    // exactly the undistorted one. See TurnQueue::forceNext.
    //
    // Every enemy goes to the front, in the order they appear. Everyone else
    // keeps their own time and their relative order.
    if (enemyOpens)
    {
        std::vector<Unit *> enemies;
        for (Unit *u : ctx.session.getUnitPtrs())
        {
            // Team 0 is the player's team (see BattleParticipantsBuilder::build).
            if (u && u->getTeam() != 0)
                enemies.push_back(u);
        }
        for (Unit *e : enemies)
            ctx.session.forceNext(e);
    }

    for (Unit *u : ctx.session.getUnitPtrs())
    {
        if (u && ctx.grid.isValid(u->getPosition()))
            ctx.grid.getTile(u->getPosition()).occupied = true;
    }

    // Carry each unit's chosen deployment facing into combat.
    for (const DeploymentEntry &placed : m_deployment.deployed())
    {
        for (Unit *u : ctx.session.getUnitPtrs())
        {
            if (u && u->getPosition() == placed.position)
            {
                u->setFacing(placed.facing);
                break;
            }
        }
    }

    if (Unit *first = ctx.session.getCurrentUnit(); first)
        ctx.cursor.setPosition(first->getPosition());

    ctx.uiManager.popById(WindowId::BattleDeployment);
    ctx.uiManager.popById(WindowId::BattleDeploymentConfirm);
    m_deploymentWindow = nullptr;
    if (ctx.unitPanelWindow)
        ctx.unitPanelWindow->clearPreview();

    ctx.flowPhase = BattleState::BattleFlowPhase::Combat;
    ctx.pendingResolution = BattleState::PendingResolution::None;
    ctx.pendingActor = nullptr;
    ctx.pendingTarget = nullptr;
    ctx.pendingActionLabel.clear();
    ctx.topBattleText.clear();
    // The first turn starts from BattleState::update() (TurnState::Idle) so the
    // tutorial / OnBattleStart dialogs, which block that loop, appear before any
    // unit acts instead of after an enemy has already moved.
    ctx.turnState = BattleState::TurnState::Idle;

    ctx.eventSystem.emit(BattleTriggerType::OnBattleStart);
}

void DeploymentPhaseController::update(float dt)
{
    BattleState::DeploymentContext ctx = m_owner.makeDeploymentContext();

    if (m_isChoosingFacing)
    {
        Input &input = Input::instance();
        IsoDirection dir = IsoDirection::SouthWest;
        bool changed = false;
        // Facing must equal the direction the cursor moves with the same key
        // (see Cursor::readMovementInput: Up/W = col-1 = NW, Right/D = row-1 =
        // NE, Down/S = col+1 = SE, Left/A = row+1 = SW). Arrows and WASD both
        // work, matching the cursor controls.
        if (input.isKeyPressed(KeyCode::Up, false) || input.isKeyPressed(KeyCode::W, false))
        {
            dir = IsoDirection::NorthWest;
            changed = true;
        }
        else if (input.isKeyPressed(KeyCode::Right, false) || input.isKeyPressed(KeyCode::D, false))
        {
            dir = IsoDirection::NorthEast;
            changed = true;
        }
        else if (input.isKeyPressed(KeyCode::Down, false) || input.isKeyPressed(KeyCode::S, false))
        {
            dir = IsoDirection::SouthEast;
            changed = true;
        }
        else if (input.isKeyPressed(KeyCode::Left, false) || input.isKeyPressed(KeyCode::A, false))
        {
            dir = IsoDirection::SouthWest;
            changed = true;
        }

        if (changed && m_deployment.setFacing(m_facingChoiceInstanceId, dir))
        {
            // Live-update the preview pawn so its feet arrow rotates with the
            // input instead of waiting for a full preview rebuild.
            if (const DeploymentEntry *placed = m_deployment.deployedEntryFor(m_facingChoiceInstanceId))
            {
                if (Unit *preview = previewUnitAt(placed->position))
                    preview->setFacing(dir);
            }
        }
    }
    else if (!ctx.uiManager.hasBlockingWindow())
    {
        // The camera is not driven here: BattleState owns BattleCameraController,
        // whose free-control pass drives the battlefield camera's dead zone in
        // both deployment and combat. Chasing the cursor with
        // Camera::trackTarget() here made deployment follow the cursor (combat
        // did not).
        ctx.cursor.update(ctx.battleMap.cols(), ctx.battleMap.rows(), dt);
    }

    const Vec2i cursorPos = ctx.cursor.getPosition();
    ctx.hoveredUnit = previewUnitAt(cursorPos);

    refreshDeploymentWindow();

    if (ctx.unitPanelWindow)
    {
        // The left rail is the finite party roster: the selected unit as a card,
        // its neighbours as compact rows.
        feedRosterCarousel();
    }
}

Unit *DeploymentPhaseController::previewUnitAt(Vec2i pos) const
{
    return unitAt(m_deploymentPreviewUnits, pos);
}

const DeploymentEntry *DeploymentPhaseController::leftRailEntry() const
{
    if (m_isChoosingFacing)
        return m_deployment.deployedEntryFor(m_facingChoiceInstanceId);
    if (m_deployment.hasGrabbedUnit())
        return m_deployment.grabbedEntry();
    return m_deployment.selectedEntry();
}

const Unit *DeploymentPhaseController::facingChoiceUnit() const
{
    if (!m_isChoosingFacing)
        return nullptr;
    if (const DeploymentEntry *placed = m_deployment.deployedEntryFor(m_facingChoiceInstanceId))
        return previewUnitAt(placed->position);
    return nullptr;
}

IsoDirection DeploymentPhaseController::facingChoiceSelection() const
{
    if (const DeploymentEntry *placed = m_deployment.deployedEntryFor(m_facingChoiceInstanceId))
        return placed->facing;
    return IsoDirection::SouthWest;
}

void DeploymentPhaseController::undoFacingChoice()
{
    if (!m_isChoosingFacing)
        return;

    const int id = m_facingChoiceInstanceId;
    if (m_deployment.unplaceUnit(id) && m_deployment.grabUnit(id))
    {
        syncDeploymentPreviewUnits();
        m_isChoosingFacing = false;
        m_facingChoiceInstanceId = -1;
        refreshDeploymentWindow();
    }
}

void DeploymentPhaseController::presetFacingTowardNearestEnemy(int instanceId, Vec2i pos)
{
    const Unit *nearest = nullptr;
    int bestDist = INT_MAX;
    for (const Unit *u : m_deploymentPreviewUnits)
    {
        if (!u || u->getTeam() == 0)
            continue;
        const int dist = manhattanDistance(pos, u->getPosition());
        if (dist < bestDist)
        {
            bestDist = dist;
            nearest = u;
        }
    }
    if (!nearest)
        return;

    (void)m_deployment.setFacing(instanceId, isoDirectionForTileDelta(nearest->getPosition() - pos));
}

void DeploymentPhaseController::releaseGrabbedUnit()
{
    m_deployment.releaseGrabbed();
    refreshDeploymentWindow();
}

void DeploymentPhaseController::resetOnExit()
{
    for (Unit *u : m_deploymentPreviewUnits)
        delete u;
    m_deploymentPreviewUnits.clear();
    m_deploymentWindow = nullptr;
    m_isChoosingFacing = false;
    m_facingChoiceInstanceId = -1;
    m_carouselData.clear();
}

bool DeploymentPhaseController::handleUIEvent(const UIEvent &event)
{
    BattleState::DeploymentContext ctx = m_owner.makeDeploymentContext();

    if (event.windowId == WindowId::Equipment && event.type == UIEventType::ActionCanceled)
    {
        ctx.uiManager.popById(WindowId::Equipment);
        return true;
    }

    if (event.windowId == WindowId::BattleDeploymentConfirm && event.type == UIEventType::ConfirmResult)
    {
        ctx.uiManager.popById(WindowId::BattleDeploymentConfirm);
        if (event.confirmed)
            startCombatPhase();
        return true;
    }

    if (event.windowId != WindowId::BattleDeployment || event.type != UIEventType::ActionSelected)
        return false;

    const bool wasGrabbed = m_deployment.hasGrabbedUnit();

    // While picking a freshly-placed unit's facing, the only meaningful
    // actions are Accept (keep it) and Back (undo the placement and put the
    // unit back on the cursor). Q/E cycling, Details and StartCombat are
    // deliberately swallowed.
    if (m_isChoosingFacing)
    {
        if (event.actionId == ActionId::Accept)
        {
            m_isChoosingFacing = false;
            m_facingChoiceInstanceId = -1;
            refreshDeploymentWindow();
            return true;
        }
        if (event.actionId == ActionId::Back)
        {
            undoFacingChoice();
            return true;
        }
        return true;
    }

    switch (event.actionId)
    {
    case ActionId::CyclePrev:
    case ActionId::CycleNext:
    {
        const int direction = event.actionId == ActionId::CycleNext ? 1 : -1;
        // While carrying a unit the cycle only visits deployable (unplaced)
        // entries; with empty hands it visits the whole roster, including units
        // already on the field so they can be picked back up.
        m_deployment.cycleSelection(direction, /*includePlaced=*/!wasGrabbed);
        if (wasGrabbed)
            syncDeploymentPreviewUnits();
        syncCursorToSelection();
        refreshDeploymentWindow();
        return true;
    }
    case ActionId::Accept:
    {
        const Vec2i cursorPos = ctx.cursor.getPosition();

        if (wasGrabbed)
        {
            if (!m_deployment.isSpawnTile(cursorPos))
            {
                m_owner.flashInvalidTarget();
                return true;
            }

            if (m_deployment.isOccupied(cursorPos))
            {
                // Deliberately no implicit swap: a held unit never silently
                // bumps a placed one. To move the occupant, select it (hover or
                // Q/E) and press Accept to pick it up first.
                m_owner.flashInvalidTarget();
                return true;
            }

            const int placedInstanceId = m_deployment.hasGrabbedUnit()
                                             ? m_deployment.grabbedEntry()->instanceId
                                             : -1;
            if (m_deployment.placeGrabbed(cursorPos))
            {
                // Default the newly placed unit to face its nearest enemy so
                // the plain Accept→Accept placement flow aims outward without
                // forcing extra arrow presses.
                if (placedInstanceId >= 0)
                    presetFacingTowardNearestEnemy(placedInstanceId, cursorPos);
                syncDeploymentPreviewUnits();
                if (placedInstanceId >= 0)
                {
                    m_facingChoiceInstanceId = placedInstanceId;
                    m_isChoosingFacing = true;
                }
                refreshDeploymentWindow();
            }
            return true;
        }

        const DeploymentEntry *selected = m_deployment.selectedEntry();
        if (!selected)
            return true;

        // Enter acts on the portrait-selected unit. A deployed unit is picked
        // back up into the hand (unless it is a locked/forced placement), an
        // unplaced one is grabbed ready for placement.
        if (m_deployment.isUnitPlaced(selected->instanceId))
        {
            const DeploymentEntry *placed = m_deployment.deployedEntryFor(selected->instanceId);
            if (!placed || placed->locked)
            {
                m_owner.flashInvalidTarget();
                return true;
            }
            if (m_deployment.unplaceUnit(selected->instanceId) && m_deployment.grabUnit(selected->instanceId))
            {
                syncDeploymentPreviewUnits();
                refreshDeploymentWindow();
            }
            return true;
        }

        if (m_deployment.grabSelected())
            refreshDeploymentWindow();
        return true;
    }
    case ActionId::Details:
    {
        PartyContext &partyContext = PartyContext::instance();
        partyContext.ensureInitialized();

        const DeploymentEntry *target = m_deployment.grabbedEntry();
        if (!target)
        {
            if (ctx.hoveredUnit && !ctx.hoveredUnit->isDead())
            {
                if (ctx.hoveredUnit->getTeam() != 0)
                {
                    // Enemy/neutral preview unit — no roster entry to equip;
                    // show its live stats instead of the selected player unit.
                    m_owner.battleMenu().showInspectWindow(ctx.hoveredUnit);
                    return true;
                }
                const DeploymentEntry *hoverEntry = m_deployment.deployedEntryAt(ctx.hoveredUnit->getPosition());
                if (hoverEntry)
                    target = hoverEntry;
            }
        }
        if (!target)
            target = m_deployment.selectedEntry();
        if (!target)
            return true;

        const RosterUnit *rosterUnit = partyContext.roster().findById(target->instanceId);
        if (!rosterUnit)
            return true;

        auto *details = ctx.uiManager.push<UnitDetailWindow>(
            WindowId::Equipment, *rosterUnit, partyContext.roster(),
            partyContext.inventory(), partyContext.gearCatalog());
        details->setFont(FontManager::instance().get(FontRole::Body));
        return true;
    }
    case ActionId::Back:
        if (wasGrabbed)
        {
            m_deployment.releaseGrabbed();
            refreshDeploymentWindow();
            return true;
        }
        m_owner.battleMenu().showSystemMenu();
        return true;
    case ActionId::StartCombat:
        if (!m_deployment.canStartBattle())
            return true;

        pushStartBattleConfirm(ctx.uiManager);
        return true;
    default:
        break;
    }

    return true; // matched BattleDeployment/ActionSelected but no known actionId — still "ours"
}