#include "ui/windows/ListPanelWindow.h"

#include "config/GameConstants.h"
#include "engine/input/Input.h"
#include "engine/input/KeyCode.h"
#include "engine/math/Rect.h"
#include "engine/renderer/Aligment.h"
#include "engine/renderer/Font.h"
#include "engine/renderer/FontManager.h"
#include "engine/renderer/Renderer.h"
#include "engine/ui/TextBlock.h"
#include "ui/kit/PanelKit.h"

#include <cmath>
#include <algorithm>

namespace
{
    constexpr float kPanelW = 960.0f;
    constexpr float kPanelH = 560.0f;
    constexpr float kFooterH = 30.0f;
    constexpr float kRowH = 38.0f;
    constexpr float kScrollW = 10.0f;

    struct Layout
    {
        Rectf panel;
        Rectf inner;
        Rectf list;
        Rectf detail;
        Rectf hint;
    };

    Layout computeLayout()
    {
        Layout l;
        l.panel = Rectf{(GameConstants::VIEW_W - kPanelW) * 0.5f, (GameConstants::VIEW_H - kPanelH) * 0.5f,
                        kPanelW, kPanelH};
        l.inner = Rectf{l.panel.x + 12.0f, l.panel.y + 52.0f, l.panel.w - 24.0f, l.panel.h - 52.0f - 10.0f};
        const float bodyH = l.inner.h - kFooterH;
        const float listW = std::floor(l.inner.w * 0.44f);
        l.list = Rectf{l.inner.x, l.inner.y, listW, bodyH};
        l.detail = Rectf{l.inner.x + listW + 10.0f, l.inner.y, l.inner.w - listW - 10.0f, bodyH};
        l.hint = Rectf{l.inner.x, l.inner.y + bodyH, l.inner.w, kFooterH};
        return l;
    }

    Color toneColor(ListPanelWindow::Tone tone, const RoomPalette &palette)
    {
        switch (tone)
        {
        case ListPanelWindow::Tone::Gold:
            return palette.gold;
        case ListPanelWindow::Tone::Good:
            return palette.success;
        case ListPanelWindow::Tone::Danger:
            return palette.danger;
        case ListPanelWindow::Tone::Dim:
            return palette.textDim;
        case ListPanelWindow::Tone::Normal:
            break;
        }
        return palette.text;
    }
}

ListPanelWindow::ListPanelWindow(WindowId id, ThemeId theme, std::string title)
    : UIWindow(id, true, false), m_theme(theme), m_title(std::move(title))
{
}

int ListPanelWindow::visibleRows() const
{
    return std::max(1, static_cast<int>((computeLayout().list.h - 8.0f) / kRowH));
}

void ListPanelWindow::setRows(std::vector<Row> rows)
{
    m_rows = std::move(rows);
    const int count = static_cast<int>(m_rows.size());
    m_selected = count > 0 ? std::clamp(m_selected, 0, count - 1) : 0;
    m_scroll = PanelKit::scrollToKeepVisible(m_scroll, m_selected, visibleRows(), count);
}

void ListPanelWindow::handleInput(const Input &input)
{
    const int count = static_cast<int>(m_rows.size());

    const bool upHit = m_upRepeat.tick(m_lastDt, input.isKeyDown(KeyCode::Up) || input.isKeyDown(KeyCode::W));
    const bool downHit = m_downRepeat.tick(m_lastDt, input.isKeyDown(KeyCode::Down) || input.isKeyDown(KeyCode::S));
    const bool upFresh = input.isKeyPressed(KeyCode::Up, false) || input.isKeyPressed(KeyCode::W, false);
    const bool downFresh = input.isKeyPressed(KeyCode::Down, false) || input.isKeyPressed(KeyCode::S, false);

    if (count > 0)
    {
        if (upHit && (upFresh || m_selected > 0))
            m_selected = (m_selected + count - 1) % count;
        else if (downHit && (downFresh || m_selected < count - 1))
            m_selected = (m_selected + 1) % count;
        m_scroll = PanelKit::scrollToKeepVisible(m_scroll, m_selected, visibleRows(), count);
    }

    if (input.isKeyPressed(KeyCode::Accept, false) && m_selected >= 0 && m_selected < count)
    {
        const Row &row = m_rows[static_cast<std::size_t>(m_selected)];
        if (row.enabled && row.action != ActionId::None)
            emit(UIEvent{.type = UIEventType::ActionSelected, .windowId = id(), .actionId = row.action, .index = m_selected});
        return;
    }

    if (m_inspect && input.isKeyPressed(KeyCode::Details, false) && m_selected >= 0 && m_selected < count)
    {
        emit(UIEvent{.type = UIEventType::ActionSelected, .windowId = id(), .actionId = ActionId::Details, .index = m_selected});
        return;
    }

    if (input.isKeyPressed(KeyCode::Back, false))
        emit(UIEvent{.type = UIEventType::ActionCanceled, .windowId = id(), .actionId = ActionId::Close});
}

void ListPanelWindow::update(float dt)
{
    m_lastDt = dt;
    m_upRepeat.start(0.35f, 0.09f);
    m_downRepeat.start(0.35f, 0.09f);
}

void ListPanelWindow::render(Renderer *renderer) const
{
    if (!renderer || !m_font)
        return;

    const RoomPalette &palette = RoomTheme::palette(m_theme);
    const Layout layout = computeLayout();

    renderer->setBlendMode(Renderer::BlendMode::Blend);
    renderer->setDrawColor(Color{0, 0, 0, 120});
    renderer->fillRect(Rectf{0.0f, 0.0f, static_cast<float>(GameConstants::VIEW_W), static_cast<float>(GameConstants::VIEW_H)});

    const Font *heading = FontManager::instance().get(FontRole::Heading);
    PanelKit::drawFrame(*renderer, layout.panel, palette);
    PanelKit::drawHeader(*renderer, heading ? heading : m_font, layout.panel, m_title, palette);
    if (!m_chip.empty())
        PanelKit::drawChip(*renderer, m_font,
                           Rectf{layout.panel.x + layout.panel.w - 200.0f, layout.panel.y + 9.0f, 180.0f, 30.0f},
                           m_chip, palette);

    PanelKit::drawWell(*renderer, layout.list, palette);
    PanelKit::drawWell(*renderer, layout.detail, palette);

    const int count = static_cast<int>(m_rows.size());
    if (count == 0)
    {
        renderer->renderTextInRect(m_font, m_emptyText, layout.list, palette.textDim,
                                   HorizontalAlign::Center, VerticalAlign::Middle, false, false, false);
    }
    else
    {
        const int visible = visibleRows();
        const int start = std::clamp(m_scroll, 0, std::max(0, count - visible));
        const int end = std::min(count, start + visible);
        const float rowW = layout.list.w - 12.0f - kScrollW;

        float rowY = layout.list.y + 4.0f;
        for (int i = start; i < end; ++i)
        {
            const Row &row = m_rows[static_cast<std::size_t>(i)];
            const bool isSelected = (i == m_selected);
            const Rectf rowRect{layout.list.x + 6.0f, rowY, rowW, kRowH - 2.0f};
            if (isSelected)
                PanelKit::drawSelection(*renderer, rowRect, palette);

            const Color textColor = !row.enabled ? palette.textDim
                                    : isSelected ? palette.selectedText
                                                 : palette.text;
            const float rightW = row.right.empty() ? 0.0f : rowRect.w * 0.28f;
            renderer->renderTextInRect(m_font, row.label,
                                       Rectf{rowRect.x + 14.0f, rowRect.y, rowRect.w - 20.0f - rightW, rowRect.h},
                                       textColor, HorizontalAlign::Left, VerticalAlign::Middle, false, false, false);
            if (!row.right.empty())
                renderer->renderTextInRect(m_font, row.right,
                                           Rectf{rowRect.x + rowRect.w - rightW - 8.0f, rowRect.y, rightW, rowRect.h},
                                           row.done ? palette.success : toneColor(row.rightTone, palette),
                                           HorizontalAlign::Right, VerticalAlign::Middle, false, false, false);
            rowY += kRowH;
        }

        PanelKit::drawScrollbar(*renderer,
                                Rectf{layout.list.x + layout.list.w - kScrollW - 4.0f, layout.list.y + 4.0f,
                                      kScrollW, layout.list.h - 8.0f},
                                count, visible, start, palette);
    }

    if (count > 0 && m_selected >= 0 && m_selected < count)
    {
        const Row &row = m_rows[static_cast<std::size_t>(m_selected)];
        const Rectf pane{layout.detail.x + 16.0f, layout.detail.y + 12.0f,
                         layout.detail.w - 32.0f, layout.detail.h - 24.0f};

        float y = pane.y;
        renderer->renderTextInRect(heading ? heading : m_font, row.detailTitle.empty() ? row.label : row.detailTitle,
                                   Rectf{pane.x, y, pane.w, 30.0f}, palette.selectedText,
                                   HorizontalAlign::Left, VerticalAlign::Middle, false, false, false);
        y += 30.0f;
        if (!row.detailSubtitle.empty())
        {
            renderer->renderTextInRect(m_font, row.detailSubtitle, Rectf{pane.x, y, pane.w, 22.0f}, palette.accent,
                                       HorizontalAlign::Left, VerticalAlign::Middle, false, false, false);
            y += 24.0f;
        }
        renderer->setDrawColor(palette.border);
        renderer->fillRect(Rectf{pane.x, y + 4.0f, pane.w, 1.0f});
        y += 14.0f;

        const float footerH = row.detailFooter.empty() ? 0.0f : 56.0f;
        TextBlock::render(*renderer, {TextBlock::Line{m_font, row.detailBody, palette.text}},
                          Rectf{pane.x, y, pane.w, pane.y + pane.h - y - footerH},
                          TextBlock::Anchor::TopLeft, pane.w, 3.0f, HorizontalAlign::Left, true);

        if (!row.detailFooter.empty())
            TextBlock::render(*renderer, {TextBlock::Line{m_font, row.detailFooter, palette.gold}},
                              Rectf{pane.x, pane.y + pane.h - footerH, pane.w, footerH},
                              TextBlock::Anchor::BottomLeft, pane.w, 3.0f, HorizontalAlign::Left, true);
    }

    PanelKit::drawHintBar(*renderer, m_font, layout.hint, m_hint, palette);
}
