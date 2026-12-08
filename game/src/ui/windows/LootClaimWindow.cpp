#include "ui/windows/LootClaimWindow.h"

#include "config/GameConstants.h"
#include "engine/input/Input.h"
#include "engine/input/KeyCode.h"
#include "engine/math/Rect.h"
#include "engine/renderer/Aligment.h"
#include "engine/renderer/Color.h"
#include "engine/renderer/Font.h"
#include "engine/renderer/FontManager.h"
#include "engine/renderer/Renderer.h"
#include "inventory/Gear.h"
#include "ui/ActionId.h"
#include "ui/UITheme.h"

#include <algorithm>

namespace
{
    constexpr float kPanelW = 760.0f;
    constexpr float kPanelH = 420.0f;
    constexpr float kRowH = 34.0f;
}

LootClaimWindow::LootClaimWindow(WindowId id, const std::vector<std::string> &pendingLoot,
                                 const Inventory &inventory, const GearCatalog &catalog,
                                 std::function<std::uint32_t(ItemId)> equippedCount)
    : UIWindow(id, true, false),
      m_pendingLoot(&pendingLoot),
      m_inventory(&inventory),
      m_catalog(&catalog),
      m_equippedCount(std::move(equippedCount))
{
    refresh();
}

void LootClaimWindow::refresh()
{
    m_mode = Mode::Offer;
    m_discardRows.clear();
    m_selected = 0;
    if (selectionCount() > 0 && !selectionEnabled(m_selected))
        moveSelection(1);
}

void LootClaimWindow::moveSelection(int step)
{
    const int count = selectionCount();
    if (count <= 0)
    {
        m_selected = 0;
        return;
    }

    for (int attempt = 0; attempt < count; ++attempt)
    {
        m_selected = (m_selected + step + count) % count;
        if (selectionEnabled(m_selected))
            return;
    }
}

void LootClaimWindow::rebuildDiscardRows()
{
    m_discardRows.clear();
    if (!m_inventory || !m_catalog)
        return;

    for (const ItemStack &stack : m_inventory->stacks())
    {
        const Gear *gear = m_catalog->find(stack.itemId);
        const std::uint32_t equipped = m_equippedCount ? m_equippedCount(stack.itemId) : 0;
        m_discardRows.push_back(DiscardRow{
            .itemId = stack.itemId,
            .name = gear ? gear->displayName : "Item #" + std::to_string(stack.itemId),
            .quantity = stack.quantity,
            .enabled = gear && m_inventory->quantity(stack.itemId) > equipped,
        });
    }
}

int LootClaimWindow::selectionCount() const
{
    return m_mode == Mode::Offer ? 3 : static_cast<int>(m_discardRows.size());
}

bool LootClaimWindow::selectionEnabled(int index) const
{
    if (m_mode == Mode::SelectDiscard)
        return index >= 0 && index < static_cast<int>(m_discardRows.size()) &&
               m_discardRows[static_cast<std::size_t>(index)].enabled;
    if (index == 0)
    {
        if (!m_pendingLoot || m_pendingLoot->empty() || !m_inventory || !m_catalog ||
            m_inventory->remainingCapacity() == 0)
            return false;
        return m_catalog->findByKey(m_pendingLoot->front()) != nullptr;
    }
    if (index == 1)
    {
        if (!m_inventory || !m_catalog || m_inventory->remainingCapacity() != 0)
            return false;
        return std::any_of(m_inventory->stacks().begin(), m_inventory->stacks().end(),
                           [this](const ItemStack &stack)
                           {
                               const std::uint32_t equipped = m_equippedCount ? m_equippedCount(stack.itemId) : 0;
                               return m_catalog->find(stack.itemId) &&
                                      m_inventory->quantity(stack.itemId) > equipped;
                           });
    }
    return index == 2;
}

void LootClaimWindow::handleInput(const Input &input)
{
    const bool up = m_upRepeat.tick(m_lastDt, input.isKeyDown(KeyCode::Up) || input.isKeyDown(KeyCode::W));
    const bool down = m_downRepeat.tick(m_lastDt, input.isKeyDown(KeyCode::Down) || input.isKeyDown(KeyCode::S));
    const bool upFresh = input.isKeyPressed(KeyCode::Up, false) || input.isKeyPressed(KeyCode::W, false);
    const bool downFresh = input.isKeyPressed(KeyCode::Down, false) || input.isKeyPressed(KeyCode::S, false);

    if (input.isKeyPressed(KeyCode::Back, false))
    {
        if (m_mode == Mode::SelectDiscard)
        {
            m_mode = Mode::Offer;
            m_selected = 0;
            if (!selectionEnabled(m_selected))
                moveSelection(1);
        }
        return;
    }

    const int count = selectionCount();
    if (count > 0)
    {
        if (up && (upFresh || m_selected > 0))
            moveSelection(-1);
        else if (down && (downFresh || m_selected < count - 1))
            moveSelection(1);
    }

    if (!input.isKeyPressed(KeyCode::Accept, false) || !selectionEnabled(m_selected))
        return;

    if (m_mode == Mode::SelectDiscard)
    {
        emit(UIEvent{.type = UIEventType::ActionSelected,
                     .windowId = id(),
                     .actionId = ActionId::ReplaceLoot,
                     .index = m_selected});
        return;
    }

    if (m_selected == 0)
        emit(UIEvent{.type = UIEventType::ActionSelected, .windowId = id(), .actionId = ActionId::ClaimLoot});
    else if (m_selected == 1)
    {
        m_mode = Mode::SelectDiscard;
        rebuildDiscardRows();
        m_selected = 0;
        if (!selectionEnabled(m_selected))
            moveSelection(1);
    }
    else
        emit(UIEvent{.type = UIEventType::ActionSelected, .windowId = id(), .actionId = ActionId::DiscardLoot});
}

void LootClaimWindow::update(float dt)
{
    m_lastDt = dt;
    m_upRepeat.start(0.35f, 0.09f);
    m_downRepeat.start(0.35f, 0.09f);
}

void LootClaimWindow::render(Renderer *renderer) const
{
    if (!renderer || !m_font || !m_pendingLoot || m_pendingLoot->empty())
        return;

    const Rectf panel{(GameConstants::VIEW_W - kPanelW) * 0.5f,
                      (GameConstants::VIEW_H - kPanelH) * 0.5f, kPanelW, kPanelH};
    renderer->setBlendMode(Renderer::BlendMode::Blend);
    renderer->setDrawColor(Color{12, 16, 24, 245});
    renderer->fillRect(panel);
    renderer->setDrawColor(UITheme::PopupBorder);
    renderer->drawRect(panel);

    const Font *heading = FontManager::instance().get(FontRole::Heading);
    if (!heading)
        heading = m_font;
    renderer->renderTextInRect(heading,
                               m_mode == Mode::Offer ? "Loot" : "Choose an item to discard",
                               Rectf{panel.x + 24.0f, panel.y + 16.0f, panel.w - 48.0f, 40.0f},
                               UITheme::SelectedText,
                               HorizontalAlign::Center, VerticalAlign::Middle,
                               false, false, false);

    const std::string &key = m_pendingLoot->front();
    const Gear *loot = m_catalog ? m_catalog->findByKey(key) : nullptr;
    const std::string name = loot ? loot->displayName : (key.empty() ? "Unavailable item" : key);
    const std::string description = loot ? loot->description : "This item is unavailable and cannot be claimed.";
    renderer->renderTextInRect(m_font, name,
                               Rectf{panel.x + 34.0f, panel.y + 74.0f, panel.w - 68.0f, 34.0f},
                               UITheme::Text, HorizontalAlign::Center, VerticalAlign::Middle,
                               false, false, false);
    renderer->renderTextInRect(m_font, description,
                               Rectf{panel.x + 44.0f, panel.y + 110.0f, panel.w - 88.0f, 56.0f},
                               UITheme::Info, HorizontalAlign::Center, VerticalAlign::Middle,
                               true, false, false);

    const float listX = panel.x + 70.0f;
    const float listW = panel.w - 140.0f;
    float rowY = panel.y + 180.0f;
    if (m_mode == Mode::Offer)
    {
        const std::string options[] = {
            "Claim loot",
            "Replace an inventory item",
            "Discard offered loot",
        };
        for (int i = 0; i < 3; ++i)
        {
            const Rectf row{listX, rowY, listW, kRowH};
            const bool enabled = selectionEnabled(i);
            if (i == m_selected)
            {
                renderer->setDrawColor(Color{70, 86, 108, 200});
                renderer->fillRect(row);
            }
            renderer->renderTextInRect(m_font, options[i],
                                       Rectf{row.x + 12.0f, row.y, row.w - 24.0f, row.h},
                                       enabled ? UITheme::Text : UITheme::Info,
                                       HorizontalAlign::Left, VerticalAlign::Middle,
                                       false, false, false);
            rowY += kRowH + 4.0f;
        }
    }
    else
    {
        const int visibleStart = std::max(0, m_selected - 2);
        const int visibleEnd = std::min(static_cast<int>(m_discardRows.size()), visibleStart + 5);
        for (int i = visibleStart; i < visibleEnd; ++i)
        {
            const DiscardRow &item = m_discardRows[static_cast<std::size_t>(i)];
            const Rectf row{listX, rowY, listW, kRowH};
            if (i == m_selected)
            {
                renderer->setDrawColor(Color{70, 86, 108, 200});
                renderer->fillRect(row);
            }
            const std::string label = item.name + " x" + std::to_string(item.quantity) +
                                      (item.enabled ? "" : " (equipped)");
            renderer->renderTextInRect(m_font, label,
                                       Rectf{row.x + 12.0f, row.y, row.w - 24.0f, row.h},
                                       item.enabled ? UITheme::Text : UITheme::Info,
                                       HorizontalAlign::Left, VerticalAlign::Middle,
                                       false, false, false);
            rowY += kRowH + 4.0f;
        }
        if (m_discardRows.empty())
            renderer->renderTextInRect(m_font, "No inventory items can be discarded.",
                                       Rectf{listX, rowY, listW, kRowH},
                                       UITheme::Info, HorizontalAlign::Center, VerticalAlign::Middle,
                                       false, false, false);
    }

    const std::string hint = m_mode == Mode::Offer
                                 ? "Up/Down: Choose   Enter: Select"
                                 : "Up/Down: Choose   Enter: Replace   Esc: Back";
    renderer->renderTextInRect(m_font, hint,
                               Rectf{panel.x + 24.0f, panel.y + panel.h - 42.0f, panel.w - 48.0f, 26.0f},
                               UITheme::Info, HorizontalAlign::Center, VerticalAlign::Middle,
                               false, false, false);
}
