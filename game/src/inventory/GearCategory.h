#pragma once

#include <string>
#include <vector>

class Gear;

// Shop/inventory filter tabs. Pure helpers so the tab logic is unit-testable.
enum class GearCategory
{
    All,
    Sword,
    Mace,
    Bow,
    Shield,
    Helmet,
    Chest,
    Gloves,
    Shoes,
    Accessory,
};

namespace GearCategories
{
    // Never returns All. Unknown gear types map to Accessory.
    [[nodiscard]] GearCategory categoryOf(const Gear &gear);

    [[nodiscard]] const char *label(GearCategory category);

    // All first, then every category in `present`, in enum order, without
    // duplicates.
    [[nodiscard]] std::vector<GearCategory> buildTabs(const std::vector<GearCategory> &present);

    [[nodiscard]] bool matches(GearCategory filter, GearCategory item);

    // Wrap-around step (+1 / -1) through `count` tabs.
    [[nodiscard]] int cycle(int index, int step, int count);
}
