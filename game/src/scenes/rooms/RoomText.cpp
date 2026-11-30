#include "scenes/rooms/RoomText.h"

#include "battle/unit/UnitData.h"
#include "data/UnitLoader.h"
#include "inventory/Gear.h"
#include "inventory/GearCatalog.h"

namespace RoomText
{
    std::string objectiveLine(const QuestDefinition &quest, const NodeLabelFn &nodeLabel)
    {
        const std::string node = nodeLabel ? nodeLabel(quest.objective.nodeId) : std::to_string(quest.objective.nodeId + 1);
        if (quest.objective.type == QuestObjectiveType::VictoryAtNode)
            return "Win the battle at node " + node + ".";
        return "Reach node " + node + ".";
    }

    std::string rewardLine(const QuestDefinition &quest, const GearCatalog &catalog)
    {
        std::string text;
        if (quest.reward.gold > 0)
            text += std::to_string(quest.reward.gold) + " gold";
        if (quest.reward.xp > 0)
            text += (text.empty() ? "" : ", ") + std::to_string(quest.reward.xp) + " XP";
        for (const std::string &key : quest.reward.items)
        {
            const Gear *gear = catalog.findByKey(key);
            text += (text.empty() ? "" : ", ") + std::string(gear ? gear->displayName : key);
        }
        return text.empty() ? "None" : text;
    }

    std::string questBody(const QuestDefinition &quest, const NodeLabelFn &nodeLabel, bool includeCost)
    {
        std::string body = quest.description.empty() ? quest.brief : quest.description;
        body += "\n\nObjective: " + objectiveLine(quest, nodeLabel);
        if (includeCost)
            body += "\nFee: " + (quest.cost > 0 ? std::to_string(quest.cost) + " gold" : std::string("none"));
        return body;
    }

    std::string unitSummary(const std::string &templatePath)
    {
        try
        {
            const UnitData data = UnitLoader::load(templatePath);
            std::string text = data.className + "  -  Level " + std::to_string(data.level);
            text += "\nHP " + std::to_string(data.maxHp) + "   MP " + std::to_string(data.maxMp);
            text += "\nATK " + std::to_string(data.attack) + "   DEF " + std::to_string(data.defense);
            text += "\nMAG " + std::to_string(data.magic) + "   RES " + std::to_string(data.magicDefense);
            text += "\nMove " + std::to_string(data.moveRange) + "   Range " + std::to_string(data.atkRange);
            return text;
        }
        catch (...)
        {
            return {};
        }
    }
}
