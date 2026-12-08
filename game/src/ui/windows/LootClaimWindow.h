#pragma once

#include "inventory/GearCatalog.h"
#include "inventory/Inventory.h"
#include "ui/UIKeyRepeat.h"
#include "ui/UIWindow.h"

#include <functional>
#include <string>
#include <vector>

class Font;
class Renderer;

class LootClaimWindow final : public UIWindow
{
public:
    LootClaimWindow(WindowId id, const std::vector<std::string> &pendingLoot,
                    const Inventory &inventory, const GearCatalog &catalog,
                    std::function<std::uint32_t(ItemId)> equippedCount);

    void setFont(const Font *font) { m_font = font; }
    void refresh();

    void handleInput(const Input &input) override;
    void update(float dt) override;
    void render(Renderer *renderer) const override;

private:
    enum class Mode
    {
        Offer,
        SelectDiscard,
    };

    struct DiscardRow
    {
        ItemId itemId = 0;
        std::string name;
        std::uint32_t quantity = 0;
        bool enabled = false;
    };

    void moveSelection(int step);
    void rebuildDiscardRows();
    int selectionCount() const;
    bool selectionEnabled(int index) const;

    const std::vector<std::string> *m_pendingLoot = nullptr;
    const Inventory *m_inventory = nullptr;
    const GearCatalog *m_catalog = nullptr;
    std::function<std::uint32_t(ItemId)> m_equippedCount;
    const Font *m_font = nullptr;
    std::vector<DiscardRow> m_discardRows;
    Mode m_mode = Mode::Offer;
    int m_selected = 0;
    float m_lastDt = 0.0f;
    UIKeyRepeat m_upRepeat;
    UIKeyRepeat m_downRepeat;
};
