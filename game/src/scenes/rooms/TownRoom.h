#pragma once

#include "data/TavernData.h"
#include "scenes/rooms/RoomScene.h"
#include "scenes/rooms/RoomText.h"

#include <vector>

// Town hub: entry point to the tavern, shop, party and journal rooms.
class TownRoom final : public RoomScene
{
public:
    TownRoom(StateMachine<Scene> &sm, Renderer *renderer, RoomText::NodeLabelFn nodeLabel);

protected:
    std::vector<ButtonMenuWindow::Item> menuItems() const override;
    void onMenuAction(ActionId action) override;
    void onRoomEnter() override;

private:
    RoomText::NodeLabelFn m_nodeLabel;
    std::vector<TavernLine> m_talk;
};
