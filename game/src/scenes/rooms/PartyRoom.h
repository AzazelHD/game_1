#pragma once

#include "scenes/rooms/RoomScene.h"
#include "ui/windows/ListPanelWindow.h"

#include <vector>

// Barracks: party roster with full unit sheets and skill progression. Navy theme.
class PartyRoom final : public RoomScene
{
public:
    PartyRoom(StateMachine<Scene> &sm, Renderer *renderer);

protected:
    std::vector<ButtonMenuWindow::Item> menuItems() const override;
    void onMenuAction(ActionId action) override;
    bool onOverlayEvent(const UIEvent &event) override;
    void onRoomEnter() override;

private:
    void openRoster();
    void openDetail(int instanceId);

    ListPanelWindow *m_list = nullptr;
    std::vector<int> m_instanceIds;
    int m_activeInstanceId = -1;
};
