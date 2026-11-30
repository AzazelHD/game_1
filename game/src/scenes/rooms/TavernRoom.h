#pragma once

#include "data/TavernData.h"
#include "scenes/rooms/RoomScene.h"
#include "scenes/rooms/RoomText.h"
#include "ui/windows/ListPanelWindow.h"

#include <string>
#include <vector>

// Tavern: quest board, recruitment and bar talk. Navy theme.
class TavernRoom final : public RoomScene
{
public:
    TavernRoom(StateMachine<Scene> &sm, Renderer *renderer, RoomText::NodeLabelFn nodeLabel);

protected:
    std::vector<ButtonMenuWindow::Item> menuItems() const override;
    void onMenuAction(ActionId action) override;
    bool onOverlayEvent(const UIEvent &event) override;
    void onRoomEnter() override;
    std::string statusText() const override;

private:
    enum class ListKind
    {
        None,
        QuestBoard,
        Recruit,
    };

    void openQuestBoard();
    void openRecruitList();
    void openTalk();
    void closeList();
    void refreshList();
    std::vector<ListPanelWindow::Row> questRows();
    std::vector<ListPanelWindow::Row> recruitRows();

    void onListEvent(const UIEvent &event);
    void onConfirmResult(bool confirmed);
    void acceptPendingQuest();
    void hirePendingCandidate();

    RoomText::NodeLabelFn m_nodeLabel;
    std::vector<TavernCandidate> m_candidates;
    std::vector<TavernLine> m_lore;

    ListPanelWindow *m_list = nullptr;
    ListKind m_listKind = ListKind::None;
    std::vector<std::string> m_questIds;
    std::vector<std::size_t> m_candidateIndexes;

    std::string m_pendingQuestId;
    std::size_t m_pendingCandidate = 0;
};
