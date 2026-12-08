#pragma once

#include "battle/BattleSession.h"
#include "battle/map/BattleMap.h"
#include "events/BattleEventSystem.h"

#include <array>
#include <string>

#include <nlohmann/json.hpp>

struct BattleSnapshot
{
    int schemaVersion = 1;
    std::string mapPath;
    int returnWorldNodeId = 4;
    bool tutorial = false;
    BattleSession::Snapshot session;
    BattleMap::Snapshot map;
    BattleEventSystem::Snapshot events;
    std::string randomState;
    std::vector<int> pendingRewardXp;
    Vec2i cursorPosition{};
    Vec2f cameraOffset{};
    float worldZoom = 1.0f;
    int cameraRotation = 0;
    Vec2i moveStartPosition{};
    int moveStartPointsLeft = 0;
    bool canUndoLastMove = false;
    std::string selectedSkillId;
    bool battleTutorialPending = false;
    bool tutorialDeployTipShown = false;
    std::array<bool, 6> tutorialTips{};
    std::string topBattleText;
};

class BattleSaveCodec
{
public:
    static nlohmann::json encode(const BattleSnapshot &snapshot);
    static bool decode(const nlohmann::json &value, BattleSnapshot &out);
};
