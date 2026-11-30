#pragma once

#include "data/QuestData.h"

#include <functional>
#include <string>

class GearCatalog;

// Text builders shared by the room scenes (quest board, journal, recruit and
// party lists), so the same quest or unit reads identically everywhere.
namespace RoomText
{
    using NodeLabelFn = std::function<std::string(int)>;

    [[nodiscard]] std::string objectiveLine(const QuestDefinition &quest, const NodeLabelFn &nodeLabel);
    [[nodiscard]] std::string rewardLine(const QuestDefinition &quest, const GearCatalog &catalog);

    // Description + objective, optionally followed by the quest's cost.
    [[nodiscard]] std::string questBody(const QuestDefinition &quest, const NodeLabelFn &nodeLabel,
                                        bool includeCost);

    // Class / level / core stats read from a unit template. Empty when the
    // template cannot be loaded.
    [[nodiscard]] std::string unitSummary(const std::string &templatePath);
}
