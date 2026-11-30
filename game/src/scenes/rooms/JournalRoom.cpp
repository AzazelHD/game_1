#include "scenes/rooms/JournalRoom.h"

#include "engine/renderer/FontManager.h"
#include "systems/PartyContext.h"

JournalRoom::JournalRoom(StateMachine<Scene> &sm, Renderer *renderer, RoomText::NodeLabelFn nodeLabel)
    : RoomScene(sm, renderer, ThemeId::Navy, "Journal", "Contracts and notes"),
      m_nodeLabel(std::move(nodeLabel))
{
}

void JournalRoom::onRoomEnter()
{
    openJournal();
}

std::vector<ButtonMenuWindow::Item> JournalRoom::menuItems() const
{
    return {
        ButtonMenuWindow::Item{.id = ActionId::OpenJournal, .label = "Quests", .enabled = true},
        ButtonMenuWindow::Item{.id = ActionId::Close, .label = "Close", .enabled = true},
    };
}

void JournalRoom::onMenuAction(ActionId action)
{
    if (action == ActionId::OpenJournal)
        openJournal();
    else if (action == ActionId::Close)
        leave();
}

void JournalRoom::openJournal()
{
    PartyContext &ctx = PartyContext::instance();
    ctx.ensureInitialized();
    ctx.questLog().ensureLoaded();

    const GearCatalog &catalog = ctx.gearCatalog();
    std::vector<ListPanelWindow::Row> rows;
    for (const QuestDefinition &quest : ctx.questLog().all())
    {
        const bool completed = ctx.questLog().isCompleted(quest.id);
        if (!completed && !ctx.questLog().isActive(quest.id))
            continue;

        ListPanelWindow::Row row;
        row.action = ActionId::None;
        row.label = quest.title;
        row.right = completed ? "Done" : "Active";
        row.rightTone = completed ? ListPanelWindow::Tone::Good : ListPanelWindow::Tone::Gold;
        row.done = completed;
        row.detailTitle = quest.title;
        row.detailSubtitle = quest.isMain ? "Main quest" : "Side quest";
        row.detailBody = RoomText::questBody(quest, m_nodeLabel, false);
        row.detailFooter = RoomText::rewardLine(quest, catalog);
        rows.push_back(std::move(row));
    }

    m_ui.popById(WindowId::RoomList);
    m_list = m_ui.push<ListPanelWindow>(WindowId::RoomList, theme(), "Quest Journal");
    m_list->setFont(FontManager::instance().get(FontRole::Body));
    m_list->setHint("W/S: Browse   Esc: Back");
    m_list->setEmptyText("No quests yet. Check the tavern's quest board.");
    m_list->setRows(std::move(rows));
}

bool JournalRoom::onOverlayEvent(const UIEvent &event)
{
    if (event.windowId != WindowId::RoomList)
        return false;
    if (event.type == UIEventType::ActionCanceled)
    {
        m_ui.popById(WindowId::RoomList);
        m_list = nullptr;
    }
    return true;
}
