#include "data/UnitLoader.h"
#include "battle/unit/UnitData.h"
#include "battle/unit/UnitFactory.h"
#include "battle/map/BattleMap.h"
#include "engine/core/Log.h"

Unit *UnitFactory::createUnitFromJson(const std::string &jsonPath, Vec2i position, int team)
{
    UnitData unitData = UnitLoader::load(jsonPath);
    unitData.team = team;

    RaceData raceData = getRaceData(unitData.race);
    GenderData genderData = getGenderData(unitData.gender);

    return new Unit(unitData, raceData, genderData, position);
}
