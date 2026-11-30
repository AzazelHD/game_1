#include "scenes/rooms/PartyRoom.h"

#include "battle/unit/Unit.h"

#include "data/UnitLoader.h"
#include "engine/renderer/FontManager.h"
#include "scenes/rooms/RoomText.h"

#include "battle/unit/Unit.h"
#include "systems/PartyContext.h"
#include "ui/windows/SkillProgressionWindow.h"
#include "ui/windows/UnitDetailWindow.h"

PartyRoom::PartyRoom(StateMachine<Scene> &sm, Renderer *renderer)
    : RoomScene(sm, renderer, ThemeId::Navy, "Barracks", "Your company")
{
}

void PartyRoom::onRoomEnter()
{
    openRoster();
}

std::vector<ButtonMenuWindow::Item> PartyRoom::menuItems() const
{
    return {
        ButtonMenuWindow::Item{.id = ActionId::OpenPartyMenu, .label = "Roster", .enabled = true},
        ButtonMenuWindow::Item{.id = ActionId::Close, .label = "Leave", .enabled = true},
    };
}

void PartyRoom::onMenuAction(ActionId action)
{
    if (action == ActionId::OpenPartyMenu)
        openRoster();
    else if (action == ActionId::Close)
        leave();
}

void PartyRoom::openRoster()
{
    PartyContext &ctx = PartyContext::instance();
    ctx.ensureInitialized();

    std::vector<ListPanelWindow::Row> rows;
    m_instanceIds.clear();
    for (int instanceId : ctx.party().memberIds())
    {
        const RosterUnit *unit = ctx.roster().findById(instanceId);
        if (!unit)
            continue;

        std::string name = unit->customName;
        std::string subtitle;
        try
        {
            const UnitData data = UnitLoader::load(unit->templatePath);
            if (name.empty())
                name = data.name;
        }
        catch (...)
        {
        }

        ListPanelWindow::Row row;
        row.action = ActionId::Inspect;
        row.label = name;
        row.detailTitle = name;
        row.detailBody = RoomText::unitSummary(unit->templatePath);
        row.detailFooter = "Enter: full sheet";
        rows.push_back(std::move(row));
        m_instanceIds.push_back(instanceId);
    }

    m_ui.popById(WindowId::RoomList);
    m_list = m_ui.push<ListPanelWindow>(WindowId::RoomList, theme(), "Party");
    m_list->setFont(FontManager::instance().get(FontRole::Body));
    m_list->setHint("W/S: Browse   Enter: Full sheet   Esc: Back");
    m_list->setEmptyText("The party is empty.");
    m_list->setRows(std::move(rows));
}

void PartyRoom::openDetail(int instanceId)
{
    PartyContext &ctx = PartyContext::instance();
    const RosterUnit *unit = ctx.roster().findById(instanceId);
    if (!unit)
        return;
    m_activeInstanceId = instanceId;
    auto *details = m_ui.push<UnitDetailWindow>(WindowId::RoomInspect, *unit, ctx.roster(),
                                                ctx.inventory(), ctx.gearCatalog());
    details->setFont(FontManager::instance().get(FontRole::Body));
}

bool PartyRoom::onOverlayEvent(const UIEvent &event)
{
    if (event.windowId == WindowId::RoomList)
    {
        if (event.type == UIEventType::ActionCanceled)
        {
            m_ui.popById(WindowId::RoomList);
            m_list = nullptr;
        }
        else if (event.type == UIEventType::ActionSelected && event.index >= 0 &&
                 event.index < static_cast<int>(m_instanceIds.size()))
        {
            openDetail(m_instanceIds[static_cast<std::size_t>(event.index)]);
        }
        return true;
    }

    if (event.windowId == WindowId::RoomInspect)
    {
        if (event.type == UIEventType::ActionCanceled)
        {
            m_activeInstanceId = -1;
            m_ui.popById(WindowId::RoomInspect);
        }
        else if (event.type == UIEventType::ActionSelected && event.actionId == ActionId::OpenSkills)
        {
            PartyContext &ctx = PartyContext::instance();
            if (const RosterUnit *unit = ctx.roster().findById(m_activeInstanceId))
            {
                auto *skills = m_ui.push<SkillProgressionWindow>(WindowId::PartySkills, *unit, ctx.roster());
                skills->setFont(FontManager::instance().get(FontRole::Body));
            }
        }
        return true;
    }

    if (event.windowId == WindowId::PartySkills)
    {
        if (event.type == UIEventType::ActionCanceled)
            m_ui.popById(WindowId::PartySkills);
        return true;
    }
    return false;
}
