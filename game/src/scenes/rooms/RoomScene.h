#pragma once

#include "engine/effects/ScreenTransition.h"
#include "engine/scene/Scene.h"
#include "engine/statemachine/StateMachine.h"
#include "ui/ActionId.h"
#include "ui/UIEvent.h"
#include "ui/UIManager.h"
#include "ui/kit/RoomTheme.h"
#include "ui/windows/ButtonMenuWindow.h"
#include "ui/windows/ConfirmWindow.h"
#include "ui/windows/DialogWindow.h"

#include <memory>
#include <string>
#include <vector>

class Renderer;

// Base for full-screen "room" scenes (town, tavern, shop, party, journal).
//
// A room owns:
//   - a placeholder art backdrop (gradient + title banner) drawn first, so the
//     art area stays clear for real artwork later;
//   - a compact corner menu (bottom-right) with the room's primary actions;
//   - a UIManager for overlays: big centred windows, confirms and messages.
//
// Rooms are pushed over the previous scene (the world map stays alive below)
// and `leave()` fades out and pops back to it. The corner menu only receives
// input and renders while no overlay is open.
class RoomScene : public Scene
{
public:
    RoomScene(StateMachine<Scene> &sm, Renderer *renderer, ThemeId theme, std::string title,
              std::string subtitle);

    void onEnter() override;
    void onExit() override;
    void handleInput() override;
    void update(float dt) override;
    void render(float alpha) override;

protected:
    // Rooms rebuild their primary actions whenever refreshMenu() runs.
    virtual std::vector<ButtonMenuWindow::Item> menuItems() const = 0;
    virtual void onMenuAction(ActionId action) = 0;
    // Called for every overlay event; return true when handled.
    virtual bool onOverlayEvent(const UIEvent &event)
    {
        (void)event;
        return false;
    }
    // Back on the corner menu. Default leaves the room.
    virtual void onMenuBack() { leave(); }
    virtual void onRoomEnter() {}
    // Chip drawn top-right (e.g. the party's gold). Empty = none.
    virtual std::string statusText() const { return {}; }

    void refreshMenu();
    void setMenuHint(const std::string &hint);

    // Single-line-per-entry dialog overlay; closed automatically.
    void say(std::vector<DialogWindow::Line> lines);
    void say(const std::string &speaker, const std::string &text);

    void askConfirm(const std::string &prompt, ConfirmWindow::DefaultChoice defaultChoice);

    // Fade out, then pop back to the previous scene.
    void leave();

    const RoomPalette &palette() const { return RoomTheme::palette(m_theme); }
    ThemeId theme() const { return m_theme; }
    bool overlayOpen() const { return !m_ui.empty(); }

    StateMachine<Scene> &m_sm;
    Renderer *m_renderer = nullptr;
    UIManager m_ui;

private:
    void processEvents();

    ThemeId m_theme;
    std::string m_title;
    std::string m_subtitle;
    std::string m_menuHint;

    std::unique_ptr<ButtonMenuWindow> m_menu;
    std::vector<UIEvent> m_menuEvents;
    ScreenTransition m_transition;
    bool m_leaving = false;
};
