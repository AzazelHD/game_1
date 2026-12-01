#include "scenes/rooms/ShopRoom.h"

#include "data/ShopStock.h"
#include "engine/renderer/FontManager.h"
#include "inventory/GearCatalog.h"
#include "systems/PartyContext.h"

#include <optional>

ShopRoom::ShopRoom(StateMachine<Scene> &sm, Renderer *renderer)
    : RoomScene(sm, renderer, ThemeId::Warm, "The Armory", "Riverwatch  -  Arms, armor and trinkets")
{
}

std::string ShopRoom::statusText() const
{
    PartyContext &ctx = PartyContext::instance();
    ctx.ensureInitialized();
    return "Gold  " + std::to_string(ctx.gold());
}

std::vector<ButtonMenuWindow::Item> ShopRoom::menuItems() const
{
    return {
        ButtonMenuWindow::Item{.id = ActionId::BuyItem, .label = "Buy", .enabled = true},
        ButtonMenuWindow::Item{.id = ActionId::SellItem, .label = "Sell", .enabled = true},
        ButtonMenuWindow::Item{.id = ActionId::TradeItem, .label = "Trade", .enabled = false},
        ButtonMenuWindow::Item{.id = ActionId::Close, .label = "Leave", .enabled = true},
    };
}

void ShopRoom::onMenuAction(ActionId action)
{
    if (action == ActionId::BuyItem)
        openList(ShopWindow::Mode::Buy);
    else if (action == ActionId::SellItem)
        openList(ShopWindow::Mode::Sell);
    else if (action == ActionId::Close)
        leave();
}

void ShopRoom::openList(ShopWindow::Mode mode)
{
    PartyContext &ctx = PartyContext::instance();
    ctx.ensureInitialized();

    std::vector<const Gear *> stock;
    for (const std::string &key : ShopStock::load("assets/shop/stock.json"))
        if (const Gear *gear = ctx.gearCatalog().findByKey(key))
            stock.push_back(gear);

    // How many copies of an item the party is wearing; those cannot be sold.
    const auto equippedProvider = [&ctx](ItemId itemId) -> std::uint32_t
    {
        std::uint32_t count = 0;
        for (const RosterUnit &unit : ctx.roster().units())
        {
            for (const std::optional<ItemId> &id : unit.equippedGear.slots)
                if (id.has_value() && *id == itemId)
                    ++count;
            for (const std::optional<ItemId> &id : unit.equippedGear.accessories)
                if (id.has_value() && *id == itemId)
                    ++count;
        }
        return count;
    };

    const WindowId listId = (mode == ShopWindow::Mode::Buy) ? WindowId::ShopBuy : WindowId::ShopSell;
    m_shop = m_ui.push<ShopWindow>(listId, mode, ctx.gearCatalog(), ctx.inventory(),
                                   [&ctx]() -> int { return ctx.gold(); }, stock, equippedProvider);
    m_shop->setFont(FontManager::instance().get(FontRole::Body));
    m_shop->setTheme(theme());
}

bool ShopRoom::onOverlayEvent(const UIEvent &event)
{
    if (event.windowId == WindowId::ShopBuy || event.windowId == WindowId::ShopSell)
    {
        onShopEvent(event);
        return true;
    }
    if (event.windowId == WindowId::RoomConfirm && event.type == UIEventType::ConfirmResult)
    {
        onConfirmResult(event.confirmed);
        return true;
    }
    return false;
}

void ShopRoom::onShopEvent(const UIEvent &event)
{
    if (event.type == UIEventType::ActionCanceled)
    {
        m_ui.popById(event.windowId);
        m_shop = nullptr;
        m_pendingIndex = -1;
        return;
    }
    if (event.type != UIEventType::ActionSelected || !m_shop || event.index < 0)
        return;

    const auto index = static_cast<std::size_t>(event.index);
    std::string prompt;

    if (event.actionId == ActionId::BuyItem)
    {
        if (index >= m_shop->buyCount())
            return;
        const ShopWindow::BuyRow &row = m_shop->buyRow(index);
        m_pendingBuy = true;
        prompt = row.gear ? "Buy " + row.gear->displayName + " for " + std::to_string(row.price) + " gold?"
                          : std::string("Buy?");
    }
    else if (event.actionId == ActionId::SellItem)
    {
        if (index >= m_shop->sellCount())
            return;
        const ShopWindow::SellRow &row = m_shop->sellRow(index);
        if (row.equippedCount > 0)
            return;
        m_pendingBuy = false;
        prompt = "Sell " + row.name + " for " + std::to_string(row.price) + " gold?";
    }
    else
    {
        return;
    }

    m_pendingIndex = event.index;
    askConfirm(prompt);
}

void ShopRoom::onConfirmResult(bool confirmed)
{
    const int pending = m_pendingIndex;
    m_pendingIndex = -1;
    if (!confirmed || !m_shop || pending < 0)
        return;

    PartyContext &ctx = PartyContext::instance();
    ctx.ensureInitialized();
    const auto index = static_cast<std::size_t>(pending);
    std::string toast;

    if (m_pendingBuy)
    {
        if (index < m_shop->buyCount())
        {
            const ShopWindow::BuyRow &row = m_shop->buyRow(index);
            if (row.gear && ctx.purchase(*row.gear, row.price))
            {
                const std::string name = row.gear->displayName;
                const int price = row.price;
                m_shop->refresh();
                toast = "Purchased " + name + " for " + std::to_string(price) + " gold.";
            }
            else
            {
                toast = row.price > ctx.gold() ? "Not enough gold." : "Purchase failed: inventory full or item unavailable.";
            }
        }
    }
    else if (index < m_shop->sellCount())
    {
        const ShopWindow::SellRow &row = m_shop->sellRow(index);
        if (row.equippedCount == 0 && ctx.sell(row.itemId, row.price))
        {
            const std::string name = row.name;
            const int price = row.price;
            const std::size_t claimed = ctx.claimPendingRewards();
            m_shop->refresh();
            toast = "Sold " + name + " for " + std::to_string(price) + " gold.";
            if (claimed > 0)
                toast += " Pending rewards delivered: " + std::to_string(claimed) + ".";
        }
        else
            toast = "Sale failed: item unavailable or gold capacity reached.";
    }

    if (!toast.empty())
        say("Shopkeeper", toast);
}
