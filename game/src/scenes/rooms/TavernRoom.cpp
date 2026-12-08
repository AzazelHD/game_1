#include "scenes/rooms/TavernRoom.h"

#include "battle/unit/Unit.h"

#include "engine/renderer/FontManager.h"
#include "systems/PartyContext.h"
#include "ui/windows/UnitDetailWindow.h"

namespace
{
    constexpr int kPartyCap = 6;

    std::string goldChip(PartyContext &ctx)
    {
        return "Gold  " + std::to_string(ctx.gold());
    }
}

TavernRoom::TavernRoom(StateMachine<Scene> &sm, Renderer *renderer, RoomText::NodeLabelFn nodeLabel)
    : RoomScene(sm, renderer, ThemeId::Navy, "The Tavern", "Riverwatch  -  Quest board, hirelings and gossip"),
      m_nodeLabel(std::move(nodeLabel))
{
}

void TavernRoom::onRoomEnter()
{
    m_candidates = TavernData::loadCandidates("assets/tavern/candidates.json");
    m_lore = TavernData::loadLore("assets/tavern/lore.json");
}

std::string TavernRoom::statusText() const
{
    PartyContext &ctx = PartyContext::instance();
    ctx.ensureInitialized();
    return goldChip(ctx);
}

std::vector<ButtonMenuWindow::Item> TavernRoom::menuItems() const
{
    return {
        ButtonMenuWindow::Item{.id = ActionId::AcceptMission, .label = "Quest Board", .enabled = true},
        ButtonMenuWindow::Item{.id = ActionId::Recruit, .label = "Recruit", .enabled = true},
        ButtonMenuWindow::Item{.id = ActionId::Talk, .label = "Talk", .enabled = true},
        ButtonMenuWindow::Item{.id = ActionId::Close, .label = "Leave", .enabled = true},
    };
}

void TavernRoom::onMenuAction(ActionId action)
{
    switch (action)
    {
    case ActionId::AcceptMission:
        openQuestBoard();
        break;
    case ActionId::Recruit:
        openRecruitList();
        break;
    case ActionId::Talk:
        openTalk();
        break;
    case ActionId::Close:
        leave();
        break;
    default:
        break;
    }
}

void TavernRoom::openQuestBoard()
{
    PartyContext &ctx = PartyContext::instance();
    ctx.ensureInitialized();

    m_listKind = ListKind::QuestBoard;
    std::vector<ListPanelWindow::Row> rows = questRows();
    if (rows.empty())
    {
        m_listKind = ListKind::None;
        say("Quest Board", "No contracts are posted right now.");
        return;
    }

    m_list = m_ui.push<ListPanelWindow>(WindowId::RoomList, theme(), "Quest Board");
    m_list->setFont(FontManager::instance().get(FontRole::Body));
    m_list->setHint("W/S: Browse   Enter: Take contract   Esc: Back");
    m_list->setEmptyText("No contracts posted.");
    m_list->setChip(goldChip(ctx));
    m_list->setRows(std::move(rows));
}

void TavernRoom::openRecruitList()
{
    PartyContext &ctx = PartyContext::instance();
    ctx.ensureInitialized();

    m_listKind = ListKind::Recruit;
    std::vector<ListPanelWindow::Row> rows = recruitRows();
    if (rows.empty())
    {
        m_listKind = ListKind::None;
        say("Tavern", "Nobody here is looking for work.");
        return;
    }

    m_list = m_ui.push<ListPanelWindow>(WindowId::RoomList, theme(), "Hirelings");
    m_list->setFont(FontManager::instance().get(FontRole::Body));
    m_list->setHint("W/S: Browse   Enter: Hire   Tab: Full sheet   Esc: Back");
    m_list->setInspectEnabled(true);
    m_list->setChip(goldChip(ctx));
    m_list->setRows(std::move(rows));
}

void TavernRoom::openTalk()
{
    std::vector<DialogWindow::Line> lines;
    lines.reserve(m_lore.size());
    for (const TavernLine &line : m_lore)
        lines.push_back(DialogWindow::Line{.speaker = line.speaker, .text = line.text});
    if (!lines.empty())
        say(std::move(lines));
}

void TavernRoom::closeList()
{
    m_ui.popById(WindowId::RoomList);
    m_list = nullptr;
    m_listKind = ListKind::None;
    m_questIds.clear();
    m_candidateIndexes.clear();
}

std::vector<ListPanelWindow::Row> TavernRoom::questRows()
{
    PartyContext &ctx = PartyContext::instance();
    ctx.ensureInitialized();

    m_questIds.clear();
    std::vector<ListPanelWindow::Row> rows;
    for (const QuestDefinition &quest : ctx.questLog().availableQuests())
    {
        ListPanelWindow::Row row;
        row.action = ActionId::AcceptMission;
        row.label = quest.title;
        row.right = quest.cost > 0 ? std::to_string(quest.cost) + "g" : "Free";
        row.rightTone = (quest.cost > 0 && ctx.gold() < quest.cost) ? ListPanelWindow::Tone::Danger
                                                                    : ListPanelWindow::Tone::Gold;
        row.detailTitle = quest.title;
        row.detailSubtitle = quest.client.empty() ? "Notice" : quest.client;
        row.detailBody = RoomText::questBody(quest, m_nodeLabel, true);
        row.detailFooter = "Reward: " + RoomText::rewardLine(quest, ctx.gearCatalog());
        rows.push_back(std::move(row));
        m_questIds.push_back(quest.id);
    }

    return rows;
}

std::vector<ListPanelWindow::Row> TavernRoom::recruitRows()
{
    PartyContext &ctx = PartyContext::instance();
    ctx.ensureInitialized();

    m_candidateIndexes.clear();
    std::vector<ListPanelWindow::Row> rows;
    for (std::size_t i = 0; i < m_candidates.size(); ++i)
    {
        const TavernCandidate &candidate = m_candidates[i];

        bool alreadyHired = false;
        for (const RosterUnit &unit : ctx.roster().units())
        {
            if (unit.templatePath == candidate.templatePath && unit.customName == candidate.customName)
            {
                alreadyHired = true;
                break;
            }
        }
        if (alreadyHired)
            continue;

        ListPanelWindow::Row row;
        row.action = ActionId::Recruit;
        row.label = candidate.customName;
        row.right = std::to_string(candidate.cost) + "g";
        row.rightTone = ctx.gold() < candidate.cost ? ListPanelWindow::Tone::Danger : ListPanelWindow::Tone::Gold;
        row.detailTitle = candidate.customName;
        row.detailSubtitle = "For hire";
        row.detailBody = candidate.flavor;
        const std::string summary = RoomText::unitSummary(candidate.templatePath);
        if (!summary.empty())
            row.detailBody += (row.detailBody.empty() ? "" : "\n\n") + summary;
        row.detailFooter = "Hiring fee: " + std::to_string(candidate.cost) + " gold";
        rows.push_back(std::move(row));
        m_candidateIndexes.push_back(i);
    }

    return rows;
}

void TavernRoom::refreshList()
{
    if (!m_list)
        return;

    std::vector<ListPanelWindow::Row> rows = (m_listKind == ListKind::QuestBoard) ? questRows() : recruitRows();
    if (rows.empty())
    {
        closeList();
        return;
    }

    PartyContext &ctx = PartyContext::instance();
    m_list->setChip(goldChip(ctx));
    m_list->setRows(std::move(rows));
}

bool TavernRoom::onOverlayEvent(const UIEvent &event)
{
    if (event.windowId == WindowId::RoomList)
    {
        onListEvent(event);
        return true;
    }
    if (event.windowId == WindowId::RoomInspect && event.type == UIEventType::ActionCanceled)
    {
        m_ui.popById(WindowId::RoomInspect);
        return true;
    }
    if (event.windowId == WindowId::RoomConfirm && event.type == UIEventType::ConfirmResult)
    {
        onConfirmResult(event.confirmed);
        return true;
    }
    return false;
}

void TavernRoom::onListEvent(const UIEvent &event)
{
    if (event.type == UIEventType::ActionCanceled)
    {
        closeList();
        return;
    }
    if (event.type != UIEventType::ActionSelected || event.index < 0)
        return;

    PartyContext &ctx = PartyContext::instance();
    ctx.ensureInitialized();
    const auto index = static_cast<std::size_t>(event.index);

    if (m_listKind == ListKind::QuestBoard)
    {
        if (index >= m_questIds.size())
            return;
        m_pendingQuestId = m_questIds[index];
        const QuestDefinition *quest = ctx.questLog().find(m_pendingQuestId);
        std::string prompt = "Take this contract?";
        if (quest && quest->cost > 0)
            prompt += " (" + std::to_string(quest->cost) + " gold)";
        askConfirm(prompt, ConfirmWindow::DefaultChoice::Cancel);
        return;
    }

    if (m_listKind != ListKind::Recruit || index >= m_candidateIndexes.size())
        return;

    m_pendingCandidate = m_candidateIndexes[index];
    const TavernCandidate &candidate = m_candidates[m_pendingCandidate];

    if (event.actionId == ActionId::Details)
    {
        RosterUnit preview;
        preview.templatePath = candidate.templatePath;
        preview.customName = candidate.customName;
        auto *inspect = m_ui.push<UnitDetailWindow>(WindowId::RoomInspect, preview, ctx.gearCatalog());
        inspect->setFont(FontManager::instance().get(FontRole::Body));
    }
    else if (ctx.gold() < candidate.cost)
    {
        say("Tavern", "Not enough gold to hire " + candidate.customName + " (" + std::to_string(candidate.cost) + "g).");
    }
    else if (static_cast<int>(ctx.party().memberIds().size()) >= kPartyCap)
    {
        say("Tavern", "Your party is full.");
    }
    else
    {
        askConfirm("Hire " + candidate.customName + " for " + std::to_string(candidate.cost) + " gold?",
                   ConfirmWindow::DefaultChoice::Cancel);
    }
}

void TavernRoom::onConfirmResult(bool confirmed)
{
    if (!confirmed)
    {
        m_pendingQuestId.clear();
        return;
    }

    if (m_listKind == ListKind::QuestBoard)
        acceptPendingQuest();
    else if (m_listKind == ListKind::Recruit)
        hirePendingCandidate();
}

void TavernRoom::acceptPendingQuest()
{
    PartyContext &ctx = PartyContext::instance();
    ctx.ensureInitialized();

    const std::string questId = m_pendingQuestId;
    m_pendingQuestId.clear();

    const QuestDefinition *quest = ctx.questLog().find(questId);
    if (!quest)
        return;

    if (quest->cost > 0 && ctx.gold() < quest->cost)
    {
        say("Quest Board", "Not enough gold to take " + quest->title + " (" + std::to_string(quest->cost) + "g).");
        return;
    }
    if (quest->offeredAtTavern && ctx.questLog().hasActiveTavernQuest())
    {
        say("Quest Board", "You can only carry one contracted task at a time. Finish " + quest->title + " before taking another.");
        return;
    }
    if (!ctx.questLog().accept(questId))
        return;

    if (quest->cost > 0)
        ctx.spendGold(quest->cost);

    std::string accepted = "Accepted: " + quest->title;
    if (quest->cost > 0)
        accepted += " (" + std::to_string(quest->cost) + " gold paid)";
    const std::string objective = "Head to the marked node and " +
                                  std::string(quest->objective.type == QuestObjectiveType::VictoryAtNode
                                                  ? "win the battle to clear the objective."
                                                  : "reach it to clear the objective.");

    refreshList();
    say({DialogWindow::Line{.speaker = "Quest Board", .text = std::move(accepted)},
         DialogWindow::Line{.speaker = "Objective", .text = objective}});
}

void TavernRoom::hirePendingCandidate()
{
    if (m_pendingCandidate >= m_candidates.size())
        return;

    PartyContext &ctx = PartyContext::instance();
    ctx.ensureInitialized();
    const TavernCandidate &candidate = m_candidates[m_pendingCandidate];

    if (candidate.cost > 0 && !ctx.spendGold(candidate.cost))
    {
        say("Tavern", "Not enough gold.");
        return;
    }

    RosterUnit *unit = ctx.roster().recruit(candidate.templatePath, candidate.customName);
    if (unit)
    {
        std::vector<int> members = ctx.party().memberIds();
        if (static_cast<int>(members.size()) < kPartyCap)
        {
            members.push_back(unit->instanceId);
            ctx.party().setMembers(std::move(members));
        }
    }

    const std::string name = candidate.customName;
    refreshList();
    say("Tavern", name + " joined the party.");
}
