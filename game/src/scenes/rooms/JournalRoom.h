#pragma once

#include "scenes/rooms/RoomScene.h"
#include "scenes/rooms/RoomText.h"
#include "ui/windows/ListPanelWindow.h"

#include <vector>

// Journal: active and completed quests. Navy theme.
class JournalRoom final : public RoomScene
{
public:
    JournalRoom(StateMachine<Scene> &sm, Renderer *renderer, RoomText::NodeLabelFn nodeLabel);

protected:
    std::vector<ButtonMenuWindow::Item> menuItems() const override;
    void onMenuAction(ActionId action) override;
    bool onOverlayEvent(const UIEvent &event) override;
    void onRoomEnter() override;

private:
    void openJournal();

    RoomText::NodeLabelFn m_nodeLabel;
    ListPanelWindow *m_list = nullptr;
};
