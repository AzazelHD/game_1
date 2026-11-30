#include "inventory/GearCategory.h"

#include "inventory/Gear.h"

#include <algorithm>

namespace GearCategories
{
    GearCategory categoryOf(const Gear &gear)
    {
        if (dynamic_cast<const Sword *>(&gear))
            return GearCategory::Sword;
        if (dynamic_cast<const Mace *>(&gear))
            return GearCategory::Mace;
        if (dynamic_cast<const Bow *>(&gear))
            return GearCategory::Bow;
        if (dynamic_cast<const Shield *>(&gear))
            return GearCategory::Shield;
        if (dynamic_cast<const Helmet *>(&gear))
            return GearCategory::Helmet;
        if (dynamic_cast<const Chest *>(&gear))
            return GearCategory::Chest;
        if (dynamic_cast<const Gloves *>(&gear))
            return GearCategory::Gloves;
        if (dynamic_cast<const Shoes *>(&gear))
            return GearCategory::Shoes;
        return GearCategory::Accessory;
    }

    const char *label(GearCategory category)
    {
        switch (category)
        {
        case GearCategory::All:
            return "All";
        case GearCategory::Sword:
            return "Swords";
        case GearCategory::Mace:
            return "Maces";
        case GearCategory::Bow:
            return "Bows";
        case GearCategory::Shield:
            return "Shields";
        case GearCategory::Helmet:
            return "Helmets";
        case GearCategory::Chest:
            return "Armor";
        case GearCategory::Gloves:
            return "Gloves";
        case GearCategory::Shoes:
            return "Boots";
        case GearCategory::Accessory:
            return "Trinkets";
        }
        return "";
    }

    std::vector<GearCategory> buildTabs(const std::vector<GearCategory> &present)
    {
        std::vector<GearCategory> tabs{GearCategory::All};
        for (int c = static_cast<int>(GearCategory::Sword); c <= static_cast<int>(GearCategory::Accessory); ++c)
        {
            const auto category = static_cast<GearCategory>(c);
            if (std::find(present.begin(), present.end(), category) != present.end())
                tabs.push_back(category);
        }
        return tabs;
    }

    bool matches(GearCategory filter, GearCategory item)
    {
        return filter == GearCategory::All || filter == item;
    }

    int cycle(int index, int step, int count)
    {
        if (count <= 0)
            return 0;
        return ((index + step) % count + count) % count;
    }
}
