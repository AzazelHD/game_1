#pragma once

#include "engine/ui/IFocusable.h"
#include "inventory/Gear.h"
#include "inventory/GearCategory.h"
#include "inventory/Inventory.h"
#include "ui/UIKeyRepeat.h"
#include "ui/UIWindow.h"
#include "ui/WindowId.h"
#include "ui/kit/RoomTheme.h"

#include <functional>
#include <string>
#include <vector>

class Font;
class Renderer;
class GearCatalog;

// ShopWindow is the big centred buy/sell window: category tabs (cycled with
// Q/E), a scrollable list on the left and a detail pane on the right.
//
// The window keeps the full, unfiltered row lists. Tabs only change which rows
// are shown; the index carried by ActionSelected events is always the index
// into the full list (buyRow / sellRow), so owners never see the filter.
//
// The owning scene performs the actual gold/inventory transactions on
// ActionSelected (BuyItem/SellItem + row index) and calls refresh() when they
// settle.
class ShopWindow final : public UIWindow
{
public:
    enum class Mode
    {
        Buy,
        Sell,
    };

    // Buy list row — an item the shop stocks.
    struct BuyRow
    {
        const Gear *gear = nullptr;
        int price = 0;
        GearCategory category = GearCategory::Accessory;
    };

    // Sell list row — an inventory item.
    struct SellRow
    {
        ItemId itemId = 0;
        std::string name;
        std::string description;
        std::uint32_t quantity = 0;
        std::uint32_t equippedCount = 0; // copies currently worn by the party
        int price = 0;
        GearCategory category = GearCategory::Accessory;
    };

    ShopWindow(WindowId id, Mode mode, const GearCatalog &catalog, const Inventory &inventory,
               std::function<int()> goldProvider, const std::vector<const Gear *> &stock,
               std::function<std::uint32_t(ItemId)> equippedProvider);

    void setFont(const Font *font) { m_font = font; }
    void setTheme(ThemeId theme) { m_theme = theme; }
    Mode mode() const { return m_mode; }

    // Rebuilds the displayed list after a transaction changed the inventory
    // or the purse. Keeps the active tab and selection as best it can.
    void refresh();

    void handleInput(const Input &input) override;
    void update(float dt) override;
    void render(Renderer *renderer) const override;

    const BuyRow &buyRow(std::size_t index) const { return m_buyRows.at(index); }
    const SellRow &sellRow(std::size_t index) const { return m_sellRows.at(index); }
    std::size_t buyCount() const { return m_buyRows.size(); }
    std::size_t sellCount() const { return m_sellRows.size(); }

    const std::vector<GearCategory> &tabs() const { return m_tabs; }
    GearCategory activeCategory() const { return m_filter; }
    const std::vector<int> &visibleRows() const { return m_visibleRows; }

private:
    void rebuildView();
    void cycleTab(int step);
    GearCategory rowCategory(int fullIndex) const;
    int totalRows() const;

    const GearCatalog *m_catalog = nullptr;
    const Inventory *m_inventory = nullptr;
    std::function<int()> m_goldProvider;
    std::function<std::uint32_t(ItemId)> m_equippedProvider;
    std::vector<const Gear *> m_stock;

    Mode m_mode = Mode::Buy;
    ThemeId m_theme = ThemeId::Warm;
    const Font *m_font = nullptr;

    std::vector<BuyRow> m_buyRows;
    std::vector<SellRow> m_sellRows;

    std::vector<GearCategory> m_tabs;
    GearCategory m_filter = GearCategory::All;
    std::vector<int> m_visibleRows; // full-list indexes matching the filter
    int m_selected = 0;             // position inside m_visibleRows
    int m_scroll = 0;

    float m_lastDt = 0.f;
    UIKeyRepeat m_upRepeat;
    UIKeyRepeat m_downRepeat;
    UIKeyRepeat m_leftRepeat;
    UIKeyRepeat m_rightRepeat;
};
