#include "ui/windows/ShopWindow.h"

#include "config/GameConstants.h"
#include "engine/input/Input.h"
#include "engine/input/KeyCode.h"
#include "engine/math/Rect.h"
#include "engine/renderer/Aligment.h"
#include "engine/renderer/Font.h"
#include "engine/renderer/FontManager.h"
#include "engine/renderer/Renderer.h"
#include "engine/ui/TextBlock.h"
#include "inventory/GearCatalog.h"
#include "ui/ActionId.h"
#include "ui/kit/PanelKit.h"

#include <cmath>
#include <algorithm>

namespace
{
    constexpr float kPanelW = 980.0f;
    constexpr float kPanelH = 580.0f;
    constexpr float kTabsH = 32.0f;
    constexpr float kFooterH = 30.0f;
    constexpr float kRowH = 34.0f;
    constexpr float kScrollW = 10.0f;

    // The shop sells stock items for a markup over their goldValue; it buys
    // the party's items at goldValue exactly.
    constexpr int kBuyMarkup = 2;

    constexpr const char *kFallbackDescription = "A serviceable piece of kit. Nothing more is known about it.";

    struct Layout
    {
        Rectf panel;
        Rectf tabs;
        Rectf list;
        Rectf detail;
        Rectf hint;
        int visibleRows = 0;
    };

    Layout computeLayout(const RoomPalette &palette, Renderer *renderer, const Font *font,
                         const std::string &title, bool draw, int gold)
    {
        Layout layout;
        layout.panel = Rectf{(GameConstants::VIEW_W - kPanelW) * 0.5f,
                             (GameConstants::VIEW_H - kPanelH) * 0.5f, kPanelW, kPanelH};
        Rectf inner{layout.panel.x + 12.0f, layout.panel.y + 4.0f + 40.0f + 8.0f,
                    layout.panel.w - 24.0f, layout.panel.h - 4.0f - 40.0f - 8.0f - 10.0f};
        if (draw && renderer)
        {
            PanelKit::drawFrame(*renderer, layout.panel, palette);
            inner = PanelKit::drawHeader(*renderer, FontManager::instance().get(FontRole::Heading) ? FontManager::instance().get(FontRole::Heading) : font,
                                         layout.panel, title, palette);
            PanelKit::drawChip(*renderer, font,
                               Rectf{layout.panel.x + layout.panel.w - 200.0f, layout.panel.y + 9.0f, 180.0f, 30.0f},
                               "Gold  " + std::to_string(gold), palette);
        }

        layout.tabs = Rectf{inner.x, inner.y, inner.w, kTabsH};
        const float bodyY = inner.y + kTabsH + 10.0f;
        const float bodyH = inner.h - kTabsH - 10.0f - kFooterH;
        const float listW = std::floor(inner.w * 0.56f);
        layout.list = Rectf{inner.x, bodyY, listW, bodyH};
        layout.detail = Rectf{inner.x + listW + 10.0f, bodyY, inner.w - listW - 10.0f, bodyH};
        layout.hint = Rectf{inner.x, inner.y + inner.h - kFooterH, inner.w, kFooterH};
        layout.visibleRows = std::max(1, static_cast<int>((layout.list.h - 8.0f) / kRowH));
        return layout;
    }
}

ShopWindow::ShopWindow(WindowId id, Mode mode, const GearCatalog &catalog, const Inventory &inventory,
                       std::function<int()> goldProvider, const std::vector<const Gear *> &stock,
                       std::function<std::uint32_t(ItemId)> equippedProvider)
    : UIWindow(id, true, false),
      m_catalog(&catalog),
      m_inventory(&inventory),
      m_goldProvider(std::move(goldProvider)),
      m_equippedProvider(std::move(equippedProvider)),
      m_stock(stock),
      m_mode(mode)
{
    refresh();
}

int ShopWindow::totalRows() const
{
    return static_cast<int>(m_mode == Mode::Buy ? m_buyRows.size() : m_sellRows.size());
}

GearCategory ShopWindow::rowCategory(int fullIndex) const
{
    const auto i = static_cast<std::size_t>(fullIndex);
    return m_mode == Mode::Buy ? m_buyRows[i].category : m_sellRows[i].category;
}

void ShopWindow::refresh()
{
    m_buyRows.clear();
    m_sellRows.clear();

    if (m_catalog)
    {
        for (const Gear *gear : m_stock)
        {
            if (!gear || gear->goldValue <= 0)
                continue;
            m_buyRows.push_back(BuyRow{.gear = gear,
                                       .price = gear->goldValue * kBuyMarkup,
                                       .category = GearCategories::categoryOf(*gear)});
        }
    }

    if (m_inventory)
    {
        for (const ItemStack &stack : m_inventory->stacks())
        {
            std::string name = "Item #" + std::to_string(stack.itemId);
            std::string desc = kFallbackDescription;
            GearCategory category = GearCategory::Accessory;
            int price = 0;

            if (m_catalog)
            {
                if (const Gear *gear = m_catalog->find(stack.itemId))
                {
                    if (gear->key.rfind("debug_", 0) == 0)
                        continue; // debug/test gear is not merchandisable

                    name = gear->displayName;
                    price = gear->goldValue;
                    category = GearCategories::categoryOf(*gear);
                    if (!gear->description.empty())
                        desc = gear->description;
                }
            }

            if (price <= 0)
                continue; // shop will not buy items it can't value

            const std::uint32_t equippedCount = m_equippedProvider ? m_equippedProvider(stack.itemId) : 0;
            if (equippedCount > 0)
                desc += "\n\nEquipped: cannot be sold while in use.";

            m_sellRows.push_back(SellRow{
                .itemId = stack.itemId,
                .name = std::move(name),
                .description = std::move(desc),
                .quantity = stack.quantity,
                .equippedCount = equippedCount,
                .price = price,
                .category = category,
            });
        }
    }

    rebuildView();
}

void ShopWindow::rebuildView()
{
    std::vector<GearCategory> present;
    const int total = totalRows();
    for (int i = 0; i < total; ++i)
        present.push_back(rowCategory(i));

    m_tabs = GearCategories::buildTabs(present);
    if (std::find(m_tabs.begin(), m_tabs.end(), m_filter) == m_tabs.end())
        m_filter = GearCategory::All;

    m_visibleRows.clear();
    for (int i = 0; i < total; ++i)
        if (GearCategories::matches(m_filter, rowCategory(i)))
            m_visibleRows.push_back(i);

    const int count = static_cast<int>(m_visibleRows.size());
    m_selected = count > 0 ? std::clamp(m_selected, 0, count - 1) : 0;

    const Layout layout = computeLayout(RoomTheme::palette(m_theme), nullptr, m_font, "", false, 0);
    m_scroll = PanelKit::scrollToKeepVisible(m_scroll, m_selected, layout.visibleRows, count);
}

void ShopWindow::cycleTab(int step)
{
    if (m_tabs.size() < 2)
        return;
    const auto it = std::find(m_tabs.begin(), m_tabs.end(), m_filter);
    const int current = static_cast<int>(it - m_tabs.begin());
    m_filter = m_tabs[static_cast<std::size_t>(GearCategories::cycle(current, step, static_cast<int>(m_tabs.size())))];
    m_selected = 0;
    m_scroll = 0;
    rebuildView();
}

void ShopWindow::handleInput(const Input &input)
{
    const int count = static_cast<int>(m_visibleRows.size());

    const bool upHit = m_upRepeat.tick(m_lastDt, input.isKeyDown(KeyCode::Up) || input.isKeyDown(KeyCode::W));
    const bool downHit = m_downRepeat.tick(m_lastDt, input.isKeyDown(KeyCode::Down) || input.isKeyDown(KeyCode::S));
    const bool leftHit = m_leftRepeat.tick(m_lastDt, input.isKeyDown(KeyCode::Left) || input.isKeyDown(KeyCode::A));
    const bool rightHit = m_rightRepeat.tick(m_lastDt, input.isKeyDown(KeyCode::Right) || input.isKeyDown(KeyCode::D));
    const bool upFresh = input.isKeyPressed(KeyCode::Up, false) || input.isKeyPressed(KeyCode::W, false);
    const bool downFresh = input.isKeyPressed(KeyCode::Down, false) || input.isKeyPressed(KeyCode::S, false);

    if (input.isKeyPressed(KeyCode::Q, false))
        cycleTab(-1);
    else if (input.isKeyPressed(KeyCode::E, false))
        cycleTab(+1);

    if (count > 0)
    {
        if (upHit && (upFresh || m_selected > 0))
            m_selected = (m_selected + count - 1) % count;
        else if (downHit && (downFresh || m_selected < count - 1))
            m_selected = (m_selected + 1) % count;
        else if (leftHit)
            m_selected = std::max(0, m_selected - 5);
        else if (rightHit)
            m_selected = std::min(count - 1, m_selected + 5);

        const Layout layout = computeLayout(RoomTheme::palette(m_theme), nullptr, m_font, "", false, 0);
        m_scroll = PanelKit::scrollToKeepVisible(m_scroll, m_selected, layout.visibleRows, count);
    }

    if (input.isKeyPressed(KeyCode::Accept, false))
    {
        if (m_selected >= 0 && m_selected < count)
        {
            const int full = m_visibleRows[static_cast<std::size_t>(m_selected)];

            // Equipped gear is display-only in the Sell list: a worn copy
            // cannot be sold, so Enter is a no-op.
            if (m_mode == Mode::Sell && m_sellRows[static_cast<std::size_t>(full)].equippedCount > 0)
                return;

            emit(UIEvent{
                .type = UIEventType::ActionSelected,
                .windowId = id(),
                .actionId = (m_mode == Mode::Buy) ? ActionId::BuyItem : ActionId::SellItem,
                .index = full,
            });
        }
        return;
    }

    if (input.isKeyPressed(KeyCode::Back, false))
        emit(UIEvent{.type = UIEventType::ActionCanceled, .windowId = id(), .actionId = ActionId::Close});
}

void ShopWindow::update(float dt)
{
    m_lastDt = dt;
    m_upRepeat.start(0.35f, 0.09f);
    m_downRepeat.start(0.35f, 0.09f);
    m_leftRepeat.start(0.35f, 0.09f);
    m_rightRepeat.start(0.35f, 0.09f);
}

void ShopWindow::render(Renderer *renderer) const
{
    if (!renderer || !m_font)
        return;

    const RoomPalette &palette = RoomTheme::palette(m_theme);
    const int gold = m_goldProvider ? m_goldProvider() : 0;
    const bool buying = (m_mode == Mode::Buy);

    // Dim the room behind the window so the big panel reads as modal.
    renderer->setBlendMode(Renderer::BlendMode::Blend);
    renderer->setDrawColor(Color{0, 0, 0, 120});
    renderer->fillRect(Rectf{0.0f, 0.0f, static_cast<float>(GameConstants::VIEW_W), static_cast<float>(GameConstants::VIEW_H)});

    const Layout layout = computeLayout(palette, renderer, m_font,
                                        buying ? "Shop  -  Buy" : "Shop  -  Sell", true, gold);

    std::vector<std::string> tabLabels;
    tabLabels.reserve(m_tabs.size());
    for (GearCategory category : m_tabs)
        tabLabels.emplace_back(GearCategories::label(category));
    const int activeTab = static_cast<int>(std::find(m_tabs.begin(), m_tabs.end(), m_filter) - m_tabs.begin());
    PanelKit::drawTabs(*renderer, m_font, layout.tabs, tabLabels, activeTab, palette);

    PanelKit::drawWell(*renderer, layout.list, palette);
    PanelKit::drawWell(*renderer, layout.detail, palette);

    const int count = static_cast<int>(m_visibleRows.size());
    if (count == 0)
    {
        renderer->renderTextInRect(m_font, buying ? "Nothing for sale." : "Nothing to sell.", layout.list,
                                   palette.textDim, HorizontalAlign::Center, VerticalAlign::Middle,
                                   false, false, false);
    }
    else
    {
        const int start = std::clamp(m_scroll, 0, std::max(0, count - layout.visibleRows));
        const int end = std::min(count, start + layout.visibleRows);
        const float rowW = layout.list.w - 12.0f - kScrollW;

        float rowY = layout.list.y + 4.0f;
        for (int i = start; i < end; ++i)
        {
            const int full = m_visibleRows[static_cast<std::size_t>(i)];
            const bool isSelected = (i == m_selected);
            const Rectf rowRect{layout.list.x + 6.0f, rowY, rowW, kRowH - 2.0f};
            if (isSelected)
                PanelKit::drawSelection(*renderer, rowRect, palette);

            std::string name;
            std::string priceText;
            Color priceColor = palette.gold;
            std::uint32_t quantity = 0;
            bool equipped = false;

            if (buying)
            {
                const BuyRow &row = m_buyRows[static_cast<std::size_t>(full)];
                name = row.gear ? row.gear->displayName : "?";
                priceText = std::to_string(row.price) + "g";
                if (gold < row.price)
                    priceColor = palette.danger;
            }
            else
            {
                const SellRow &row = m_sellRows[static_cast<std::size_t>(full)];
                name = row.name;
                priceText = std::to_string(row.price) + "g";
                quantity = row.quantity;
                equipped = row.equippedCount > 0;
            }

            const Color textColor = isSelected ? palette.selectedText : palette.text;
            renderer->renderTextInRect(m_font, name,
                                       Rectf{rowRect.x + 14.0f, rowRect.y, rowRect.w * 0.5f, rowRect.h},
                                       textColor, HorizontalAlign::Left, VerticalAlign::Middle,
                                       false, false, false);

            if (!buying)
            {
                if (equipped)
                    renderer->renderTextInRect(m_font, "equipped",
                                               Rectf{rowRect.x + rowRect.w * 0.52f, rowRect.y, rowRect.w * 0.18f, rowRect.h},
                                               palette.success, HorizontalAlign::Left, VerticalAlign::Middle,
                                               false, false, false);
                renderer->renderTextInRect(m_font, "x" + std::to_string(quantity),
                                           Rectf{rowRect.x + rowRect.w * 0.68f, rowRect.y, rowRect.w * 0.12f, rowRect.h},
                                           palette.textDim, HorizontalAlign::Right, VerticalAlign::Middle,
                                           false, false, false);
            }

            renderer->renderTextInRect(m_font, priceText,
                                       Rectf{rowRect.x + rowRect.w * 0.78f, rowRect.y, rowRect.w * 0.22f - 8.0f, rowRect.h},
                                       priceColor, HorizontalAlign::Right, VerticalAlign::Middle,
                                       false, false, false);
            rowY += kRowH;
        }

        PanelKit::drawScrollbar(*renderer,
                                Rectf{layout.list.x + layout.list.w - kScrollW - 4.0f, layout.list.y + 4.0f,
                                      kScrollW, layout.list.h - 8.0f},
                                count, layout.visibleRows, start, palette);
    }

    // Detail pane
    if (count > 0 && m_selected >= 0 && m_selected < count)
    {
        const int full = m_visibleRows[static_cast<std::size_t>(m_selected)];
        std::string name;
        std::string description;
        std::string priceLine;
        std::string stockLine;
        GearCategory category = GearCategory::Accessory;

        if (buying)
        {
            const BuyRow &row = m_buyRows[static_cast<std::size_t>(full)];
            name = row.gear ? row.gear->displayName : "?";
            description = (row.gear && !row.gear->description.empty()) ? row.gear->description : kFallbackDescription;
            priceLine = "Price: " + std::to_string(row.price) + " gold";
            category = row.category;
        }
        else
        {
            const SellRow &row = m_sellRows[static_cast<std::size_t>(full)];
            name = row.name;
            description = row.description;
            priceLine = "Sells for: " + std::to_string(row.price) + " gold each";
            stockLine = "In stash: " + std::to_string(row.quantity);
            category = row.category;
        }

        const Font *heading = FontManager::instance().get(FontRole::Heading);
        const Rectf pane{layout.detail.x + 16.0f, layout.detail.y + 12.0f,
                         layout.detail.w - 32.0f, layout.detail.h - 24.0f};
        renderer->renderTextInRect(heading ? heading : m_font, name, Rectf{pane.x, pane.y, pane.w, 30.0f},
                                   palette.selectedText, HorizontalAlign::Left, VerticalAlign::Middle,
                                   false, false, false);
        renderer->renderTextInRect(m_font, GearCategories::label(category),
                                   Rectf{pane.x, pane.y + 30.0f, pane.w, 22.0f},
                                   palette.accent, HorizontalAlign::Left, VerticalAlign::Middle,
                                   false, false, false);
        renderer->setDrawColor(palette.border);
        renderer->fillRect(Rectf{pane.x, pane.y + 58.0f, pane.w, 1.0f});

        TextBlock::render(*renderer,
                          {TextBlock::Line{m_font, description, palette.text}},
                          Rectf{pane.x, pane.y + 68.0f, pane.w, pane.h - 68.0f - 56.0f},
                          TextBlock::Anchor::TopLeft, pane.w, 3.0f, HorizontalAlign::Left, true);

        float footY = pane.y + pane.h - 52.0f;
        if (!stockLine.empty())
        {
            renderer->renderTextInRect(m_font, stockLine, Rectf{pane.x, footY, pane.w, 24.0f},
                                       palette.textDim, HorizontalAlign::Left, VerticalAlign::Middle,
                                       false, false, false);
            footY += 26.0f;
        }
        renderer->renderTextInRect(m_font, priceLine, Rectf{pane.x, footY, pane.w, 24.0f},
                                   palette.gold, HorizontalAlign::Left, VerticalAlign::Middle,
                                   false, false, false);
    }

    PanelKit::drawHintBar(*renderer, m_font, layout.hint,
                          std::string("Q/E: Category   W/S: Browse   A/D: 5 rows   Enter: ") +
                              (buying ? "Buy" : "Sell") + "   Esc: Back",
                          palette);
}
