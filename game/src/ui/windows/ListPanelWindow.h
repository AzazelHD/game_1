#pragma once

#include "ui/ActionId.h"
#include "ui/UIKeyRepeat.h"
#include "ui/UIWindow.h"
#include "ui/WindowId.h"
#include "ui/kit/RoomTheme.h"

#include <string>
#include <vector>

class Font;
class Renderer;

// Generic big centred window: themed frame + header, scrollable list on the
// left and a detail pane on the right. Used for the quest board, recruit list,
// journal and party roster, so every dense screen shares one layout.
//
// Events: Accept emits ActionSelected (row action, row index); Tab emits
// ActionSelected with ActionId::Details when inspect is enabled; Back emits
// ActionCanceled.
class ListPanelWindow final : public UIWindow
{
public:
    enum class Tone
    {
        Normal,
        Gold,
        Good,
        Danger,
        Dim,
    };

    struct Row
    {
        ActionId action = ActionId::None;
        std::string label;
        std::string right;
        Tone rightTone = Tone::Gold;
        bool enabled = true;
        bool done = false;

        std::string detailTitle;
        std::string detailSubtitle;
        std::string detailBody;
        std::string detailFooter;
    };

    ListPanelWindow(WindowId id, ThemeId theme, std::string title);

    void setFont(const Font *font) { m_font = font; }
    void setRows(std::vector<Row> rows);
    void setHint(std::string hint) { m_hint = std::move(hint); }
    void setEmptyText(std::string text) { m_emptyText = std::move(text); }
    void setChip(std::string chip) { m_chip = std::move(chip); }
    void setInspectEnabled(bool enabled) { m_inspect = enabled; }

    int selectedIndex() const { return m_selected; }
    std::size_t rowCount() const { return m_rows.size(); }

    void handleInput(const Input &input) override;
    void update(float dt) override;
    void render(Renderer *renderer) const override;

private:
    int visibleRows() const;

    ThemeId m_theme;
    std::string m_title;
    std::string m_hint;
    std::string m_emptyText = "Nothing here.";
    std::string m_chip;
    bool m_inspect = false;
    const Font *m_font = nullptr;

    std::vector<Row> m_rows;
    int m_selected = 0;
    int m_scroll = 0;

    float m_lastDt = 0.f;
    UIKeyRepeat m_upRepeat;
    UIKeyRepeat m_downRepeat;
};
