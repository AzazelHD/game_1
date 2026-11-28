#pragma once

#include <string>
#include <functional>

struct BattleMenuItem
{
    std::string label;
    bool enabled = true;
    // Longer text revealed with Details (Tab) while this row is highlighted.
    // Empty = the row has nothing to explain. Skill rows use the skill's
    // authored description, shown in the top battle text.
    std::string detail;
    // Short right-aligned row text (an MP cost, for skills). Empty = none.
    std::string cost;
    std::function<void()> onSelect;
};
