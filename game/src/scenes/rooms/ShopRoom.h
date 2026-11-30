#pragma once

#include "scenes/rooms/RoomScene.h"
#include "ui/windows/ShopWindow.h"

#include <vector>

// Shop: buy and sell gear. Warm theme.
class ShopRoom final : public RoomScene
{
public:
    ShopRoom(StateMachine<Scene> &sm, Renderer *renderer);

protected:
    std::vector<ButtonMenuWindow::Item> menuItems() const override;
    void onMenuAction(ActionId action) override;
    bool onOverlayEvent(const UIEvent &event) override;
    std::string statusText() const override;

private:
    void openList(ShopWindow::Mode mode);
    void onShopEvent(const UIEvent &event);
    void onConfirmResult(bool confirmed);

    ShopWindow *m_shop = nullptr;
    int m_pendingIndex = -1;
    bool m_pendingBuy = false;
};
