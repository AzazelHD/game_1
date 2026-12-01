#pragma once

#include "battle/combat/TurnQueue.h"
#include "engine/math/Rect.h"
#include "ui/WindowId.h"
#include "ui/UIWindow.h"

#include <string>
#include <vector>

class Unit;
class Font;

// One row of the deployment roster index: a placeholder sprite plus the state
// that tints it and the stats the selected-unit card shows.
struct RosterCarouselEntry
{
    std::string name;
    int level = 1;
    int hp = 0;
    int maxHp = 0;
    int mp = 0;
    int maxMp = 0;
    int exp = 0;
    int expToNext = 0;
    int team = 0;
    bool placed = false;
};

// Deployment right-rail briefing: one-line objectives and defeat conditions.
struct DeploymentBriefing
{
    std::vector<std::string> victory;
    std::vector<std::string> defeat;
};

class UnitPanelWindow : public UIWindow
{
public:
    explicit UnitPanelWindow(WindowId id);

    void setFont(const Font *font) { m_font = font; }
    void setSingle(const Unit *unit);
    void setDuel(const Unit *left, const Unit *right, bool selectingTarget);
    void setActorAction(std::string action);
    void setTargetPrediction(bool visible, int damage, float hitChance, bool dealsDamage);
    // The full set of units caught by a locked AoE (or the single direct
    // target), plus the one currently focused by Q/E. The combat HUD lists
    // them in the bottom-right target panel.
    void setTargetList(std::vector<const Unit *> targets, const Unit *focused);
    void setUpcomingTurns(const std::vector<TurnEntry> &turns) { m_upcomingTurns = turns; }
    // Combat HUD visibility: hidden during walk/attack/skill playback so the
    // battlefield is completely clean.
    void setCombatHudVisible(bool visible) { m_combatHudVisible = visible; }
    // Deployment right rail: the enemy card stage, the opposing forces sorted
    // by speed (fastest first), and the briefing pinned to the footer.
    // `hovered` is the unit under the cursor; when it is one of `enemies` it
    // fills the card stage and stays there after the cursor leaves.
    void setDeploymentRail(const Unit *hovered, std::vector<const Unit *> enemies,
                           DeploymentBriefing briefing);
    // Deployment left rail: a finite carousel of the party roster. The
    // selected unit is a full card in the centre slot, with up to two previous
    // and two next units as compact rows. The window stops at the ends (empty
    // slots, no wrap), so the card's position does not jump.
    void setRoster(std::vector<RosterCarouselEntry> entries, int selectedIndex);
    void clearPreview();
    void clearPanels();

    void renderRails(Renderer *renderer, Rectf leftRail, Rectf rightRail,
                     const std::vector<TurnEntry> &upcomingTurns) const;

    void handleInput(const Input &input) override;
    void update(float dt) override;
    void render(Renderer *renderer) const override;

private:
    const Font *m_font = nullptr;
    float m_animTime = 0.0f;

    const Unit *m_leftUnit = nullptr;
    const Unit *m_rightUnit = nullptr;
    std::string m_actorAction;

    bool m_hasRoster = false;
    bool m_railsVisible = false;
    bool m_deploymentMode = false;
    bool m_combatHudVisible = false;
    bool m_selectingTarget = false;
    std::vector<const Unit *> m_targetList;
    std::vector<TurnEntry> m_upcomingTurns;
    const Unit *m_targetFocused = nullptr;
    std::vector<const Unit *> m_deploymentEnemies;
    // Enemy whose card currently fills the right rail's card stage. Kept
    // between frames so the card does not vanish when the cursor leaves an
    // enemy; falls back to the first (fastest) enemy.
    const Unit *m_deploymentFocus = nullptr;
    DeploymentBriefing m_briefing;
    std::vector<RosterCarouselEntry> m_roster;
    int m_rosterSelected = 0;
    bool m_predictionVisible = false;
    int m_predictedDamage = 0;
    float m_hitChance = 0.0f;
    bool m_dealsDamage = false;
};
