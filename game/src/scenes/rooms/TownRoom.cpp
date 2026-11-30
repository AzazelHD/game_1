#include "scenes/rooms/TownRoom.h"

#include "scenes/rooms/JournalRoom.h"
#include "scenes/rooms/PartyRoom.h"
#include "scenes/rooms/ShopRoom.h"
#include "scenes/rooms/TavernRoom.h"

#include <memory>

TownRoom::TownRoom(StateMachine<Scene> &sm, Renderer *renderer, RoomText::NodeLabelFn nodeLabel)
    : RoomScene(sm, renderer, ThemeId::Navy, "Riverwatch", "A frontier town  -  shelter, supplies and work"),
      m_nodeLabel(std::move(nodeLabel))
{
}

void TownRoom::onRoomEnter()
{
    m_talk = TavernData::loadLore("assets/town/talk.json");
}

std::vector<ButtonMenuWindow::Item> TownRoom::menuItems() const
{
    return {
        ButtonMenuWindow::Item{.id = ActionId::OpenTavern, .label = "Tavern", .enabled = true},
        ButtonMenuWindow::Item{.id = ActionId::OpenShop, .label = "Shop", .enabled = true},
        ButtonMenuWindow::Item{.id = ActionId::OpenPartyMenu, .label = "Party", .enabled = true},
        ButtonMenuWindow::Item{.id = ActionId::OpenJournal, .label = "Journal", .enabled = true},
        ButtonMenuWindow::Item{.id = ActionId::Talk, .label = "Talk", .enabled = true},
        ButtonMenuWindow::Item{.id = ActionId::Close, .label = "Leave Town", .enabled = true},
    };
}

void TownRoom::onMenuAction(ActionId action)
{
    switch (action)
    {
    case ActionId::OpenTavern:
        m_sm.push(std::make_unique<TavernRoom>(m_sm, m_renderer, m_nodeLabel));
        break;
    case ActionId::OpenShop:
        m_sm.push(std::make_unique<ShopRoom>(m_sm, m_renderer));
        break;
    case ActionId::OpenPartyMenu:
        m_sm.push(std::make_unique<PartyRoom>(m_sm, m_renderer));
        break;
    case ActionId::OpenJournal:
        m_sm.push(std::make_unique<JournalRoom>(m_sm, m_renderer, m_nodeLabel));
        break;
    case ActionId::Talk:
    {
        std::vector<DialogWindow::Line> lines;
        lines.reserve(m_talk.size());
        for (const TavernLine &line : m_talk)
            lines.push_back(DialogWindow::Line{.speaker = line.speaker, .text = line.text});
        if (!lines.empty())
            say(std::move(lines));
        break;
    }
    case ActionId::Close:
        leave();
        break;
    default:
        break;
    }
}
