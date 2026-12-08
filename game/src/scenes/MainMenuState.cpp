#include "engine/core/App.h"
#include "engine/input/Input.h"
#include "engine/input/KeyCode.h"
#include "engine/math/Rect.h"
#include "engine/math/MathUtils.h"
#include "engine/renderer/Aligment.h"
#include "engine/renderer/Font.h"
#include "engine/renderer/FontManager.h"
#include "engine/renderer/Color.h"
#include "engine/renderer/Renderer.h"
#include "engine/statemachine/StateMachine.h"
#include "config/GameConstants.h"
#include "data/SaveManager.h"
#include "data/BattleSaveCodec.h"
#include "scenes/BattleState.h"
#include "scenes/MainMenuState.h"
#include "settings/SettingsState.h"
#include "ui/windows/ButtonMenuWindow.h"
#include "ui/windows/DialogWindow.h"
#include "ui/ConfirmDialogs.h"
#include "ui/ActionId.h"
#include "ui/WindowId.h"
#include "scenes/IntroState.h"
#include "scenes/WorldMapState.h"
#include "systems/PartyContext.h"

MainMenuState::MainMenuState(StateMachine<Scene> &sm, Renderer *renderer, bool fadeInOnEnter)
    : m_stateMachine(sm),
      m_renderer(renderer),
      m_fadeInOnEnter(fadeInOnEnter)
{
}

void MainMenuState::onEnter()
{
    m_transitioning = false;
    m_saveListWindow = nullptr;
    m_saveListSlotIndexes.clear();
    m_pendingDeleteSlotIndex = -1;
    m_mainMenuItemsDirty = false;
    m_uiManager.clear();
    SaveManager::instance().loadIndex();

    m_mainMenuWindow = m_uiManager.push<ButtonMenuWindow>(WindowId::MainMenu);
    m_mainMenuWindow->setFont(FontManager::instance().get(FontRole::Heading));

    // Center horizontally (box width now follows the font); only fix the
    // vertical anchor below the title.
    m_mainMenuWindow->setPanelPosition(Vec2f{0.0f, GameConstants::VIEW_CY - 40.0f});
    m_mainMenuWindow->centerHorizontally(true);
    refreshMainMenuItems();

    if (m_fadeInOnEnter)
    {
        m_transition.start({
            .transition = ScreenTransitions::FadeIn,
            .duration = 0.5f,
            .easing = easeInOut,
        });
    }
}

void MainMenuState::onExit()
{
    m_uiManager.clear();
}

void MainMenuState::handleInput()
{
    const Input &input = Input::instance();

    // 1. GUARD FIRST: Block all actions if we are currently mid-transition
    if (m_transition.isActive() || m_transitioning)
        return;

    m_uiManager.handleInput(input);
    processUIEvents();
}

void MainMenuState::update(float dt)
{

    // This is purely for background visuals, fading animations, or UI transitions.
    if (m_transition.isActive())
    {
        m_transition.update(dt);
    }

    m_uiManager.update(dt);
}

void MainMenuState::render(float alpha)
{
    (void)alpha;
    m_renderer->clear(Color{18, 21, 29, 255});

    const std::string title = "TRPG";
    m_renderer->renderTextInRect(FontManager::instance().get(FontRole::Title),
                                 title,
                                 Rectf{0.0f, 130.0f, GameConstants::VIEW_W, 64.0f},
                                 Color{235, 240, 250, 255},
                                 HorizontalAlign::Center,
                                 VerticalAlign::Middle,
                                 false,
                                 false,
                                 false);

    m_uiManager.render(m_renderer);

    m_transition.render(m_renderer, GameConstants::VIEW_W, GameConstants::VIEW_H);
}

void MainMenuState::processUIEvents()
{
    auto events = m_uiManager.drainEvents();
    for (const UIEvent &event : events)
    {
        if (event.windowId == WindowId::SaveLoadError && event.type == UIEventType::DialogFinished)
        {
            m_uiManager.popById(WindowId::SaveLoadError);
            continue;
        }
        if (event.windowId == WindowId::SaveListDeleteConfirm && event.type == UIEventType::ConfirmResult)
        {
            m_uiManager.popById(WindowId::SaveListDeleteConfirm);
            if (event.confirmed && m_pendingDeleteSlotIndex >= 0)
            {
                if (!SaveManager::instance().deleteSave(m_pendingDeleteSlotIndex))
                {
                    auto *dialog = m_uiManager.push<DialogWindow>(WindowId::SaveLoadError);
                    dialog->setFont(FontManager::instance().get(FontRole::Body));
                    dialog->start({DialogWindow::Line{.speaker = "Save", .text = "Unable to delete this save."}});
                }
                m_pendingDeleteSlotIndex = -1;
                m_mainMenuItemsDirty = true;
                if (m_saveListWindow)
                    refreshSaveList();
            }
            continue;
        }

        if (event.windowId == WindowId::SaveList)
        {
            if (event.type == UIEventType::ActionCanceled)
            {
                closeSaveList();
            }
            else if (event.type == UIEventType::ActionSelected)
            {
                const int idx = event.index;
                if (idx < 0 || idx >= static_cast<int>(m_saveListSlotIndexes.size()))
                    continue;

                if (event.actionId == ActionId::LoadGame)
                {
                    m_transitioning = true;
                    CampaignSave save;
                    const int slotIndex = m_saveListSlotIndexes[static_cast<std::size_t>(idx)];
                    const SaveSlotInfo *slot = nullptr;
                    for (const SaveSlotInfo &candidate : SaveManager::instance().slots())
                        if (candidate.slotIndex == slotIndex)
                        {
                            slot = &candidate;
                            break;
                        }

                    if (slot && slot->kind == SaveKind::Campaign &&
                        SaveManager::instance().loadCampaign(slotIndex, save))
                    {
                        PartyContext &ctx = PartyContext::instance();
                        ctx.ensureInitialized();
                        if (ctx.applyCampaign(save))
                        {
                            m_stateMachine.replace(std::make_unique<WorldMapState>(m_stateMachine, m_renderer, save.worldNodeId));
                            return;
                        }
                    }
                    else if (slot && slot->kind == SaveKind::Battle)
                    {
                        nlohmann::json battlePayload;
                        BattleSnapshot snapshot;
                        if (SaveManager::instance().loadBattle(slotIndex, save, battlePayload) &&
                            BattleSaveCodec::decode(battlePayload, snapshot) &&
                            snapshot.returnWorldNodeId == save.worldNodeId)
                        {
                            CampaignSave consumedCampaign;
                            nlohmann::json consumedPayload;
                            if (SaveManager::instance().takeBattleSave(slotIndex, consumedCampaign, consumedPayload) &&
                                BattleSaveCodec::decode(consumedPayload, snapshot) &&
                                snapshot.returnWorldNodeId == consumedCampaign.worldNodeId)
                            {
                                PartyContext &ctx = PartyContext::instance();
                                ctx.ensureInitialized();
                                if (ctx.applyCampaign(consumedCampaign))
                                {
                                    BattleRequest request{
                                        .mapPath = snapshot.mapPath,
                                        .returnWorldNodeId = snapshot.returnWorldNodeId,
                                        .tutorial = snapshot.tutorial,
                                        .resumePayload = consumedPayload.dump(),
                                        .resumedFromOneTimeSave = true,
                                    };
                                    StateMachine<Scene> &sm = m_stateMachine;
                                    Renderer *renderer = m_renderer;
                                    auto onFinished = [nodeId = snapshot.returnWorldNodeId, tutorial = snapshot.tutorial,
                                                       &sm, renderer](bool playerWon)
                                    {
                                        if (tutorial)
                                            sm.replace(std::make_unique<WorldMapState>(sm, renderer, nodeId));
                                        else
                                            sm.replace(std::make_unique<WorldMapState>(
                                                sm, renderer, nodeId, playerWon ? nodeId : -1));
                                    };
                                    m_stateMachine.replace(std::make_unique<BattleState>(
                                        m_stateMachine, m_renderer, std::move(request), std::move(onFinished)));
                                    return;
                                }
                            }
                        }
                    }
                    m_transitioning = false;
                    auto *dialog = m_uiManager.push<DialogWindow>(WindowId::SaveLoadError);
                    dialog->setFont(FontManager::instance().get(FontRole::Body));
                    dialog->start({DialogWindow::Line{.speaker = "Save", .text = "Unable to load this save. The current campaign was not changed."}});
                }
                else if (event.actionId == ActionId::DeleteSave)
                {
                        m_pendingDeleteSlotIndex = m_saveListSlotIndexes[static_cast<std::size_t>(idx)];
                        pushDeleteSaveConfirm(m_uiManager);

                }
            }
            continue;
        }

        if (event.windowId != WindowId::MainMenu || event.type != UIEventType::ActionSelected)
            continue;

        m_transitioning = true;

        switch (event.actionId)
        {
        case ActionId::StartGame:
        {
            PartyContext &ctx = PartyContext::instance();
            ctx.ensureInitialized();
            // A New Game must never inherit a previous campaign's gold/roster/
            // party/inventory — reset the singleton to a fresh state first
            // (gold persists across New Game was the bug this fixes).
            ctx.resetForNewGame();
            m_stateMachine.replace(std::make_unique<IntroState>(m_stateMachine, m_renderer));
            return;
        }
        case ActionId::ContinueGame:
        {
            // Resume straight into the most recent campaign save — no save
            // list. Mirrors the load-save path below (loadLatestCampaign is
            // SaveManager's newest-campaign helper).
            CampaignSave save;
            PartyContext &ctx = PartyContext::instance();
            ctx.ensureInitialized();
            if (SaveManager::instance().loadLatestCampaign(save) && ctx.applyCampaign(save))
            {
                m_stateMachine.replace(std::make_unique<WorldMapState>(m_stateMachine, m_renderer, save.worldNodeId));
                return;
            }
            m_transitioning = false;
            auto *dialog = m_uiManager.push<DialogWindow>(WindowId::SaveLoadError);
            dialog->setFont(FontManager::instance().get(FontRole::Body));
            dialog->start({DialogWindow::Line{.speaker = "Save", .text = "Unable to load this save. The current campaign was not changed."}});
            break;
        }
        case ActionId::LoadGame:
        {
            openSaveList();
            m_transitioning = false;
            break;
        }
        case ActionId::OpenSettings:
        {
            m_stateMachine.push(std::make_unique<SettingsState>(m_stateMachine, m_renderer));
            m_transitioning = false;
            break;
        }
        case ActionId::QuitGame:
        {
            App::requestQuit();
            return;
        }

        default:
        {
            m_transitioning = false;
            break;
        }
        }
    }
}

void MainMenuState::openSaveList()
{
    SaveManager::instance().loadIndex();

    std::vector<ButtonMenuWindow::Item> items;
    std::vector<int> slotIndexes;
    for (const SaveSlotInfo &info : SaveManager::instance().slots())
    {
        bool enabled = true;
        std::string label = info.label;
        if (info.kind == SaveKind::Battle)
        {
            CampaignSave campaign;
            nlohmann::json payload;
            BattleSnapshot snapshot;
            enabled = SaveManager::instance().loadBattle(info.slotIndex, campaign, payload) &&
                      BattleSaveCodec::decode(payload, snapshot) &&
                      snapshot.returnWorldNodeId == campaign.worldNodeId;
            label = "Battle - " + label;
            if (!enabled)
                label += " (unavailable)";
        }
        items.push_back(ButtonMenuWindow::Item{.id = ActionId::LoadGame, .label = std::move(label), .enabled = enabled});
        slotIndexes.push_back(info.slotIndex);
    }
    if (items.empty())
        return;

    m_saveListSlotIndexes = std::move(slotIndexes);
    if (m_mainMenuWindow)
        m_mainMenuWindow->setVisible(false);

    m_saveListWindow = m_uiManager.push<ButtonMenuWindow>(WindowId::SaveList);
    m_saveListWindow->setFont(FontManager::instance().get(FontRole::Heading));
    m_saveListWindow->setPanelPosition(Vec2f{0.0f, GameConstants::VIEW_CY - 40.0f});
    m_saveListWindow->centerHorizontally(true);
    m_saveListWindow->setItems(std::move(items));
    m_saveListWindow->setDeleteMode(ActionId::DeleteSave, "X: Delete save file");
}

void MainMenuState::refreshSaveList()
{
    if (!m_saveListWindow)
        return;

    std::vector<ButtonMenuWindow::Item> items;
    std::vector<int> slotIndexes;
    for (const SaveSlotInfo &info : SaveManager::instance().slots())
    {
        bool enabled = true;
        std::string label = info.label;
        if (info.kind == SaveKind::Battle)
        {
            CampaignSave campaign;
            nlohmann::json payload;
            BattleSnapshot snapshot;
            enabled = SaveManager::instance().loadBattle(info.slotIndex, campaign, payload) &&
                      BattleSaveCodec::decode(payload, snapshot) &&
                      snapshot.returnWorldNodeId == campaign.worldNodeId;
            label = "Battle - " + label;
            if (!enabled)
                label += " (unavailable)";
        }
        items.push_back(ButtonMenuWindow::Item{.id = ActionId::LoadGame, .label = std::move(label), .enabled = enabled});
        slotIndexes.push_back(info.slotIndex);
    }
    m_saveListSlotIndexes = std::move(slotIndexes);
    if (items.empty())
    {
        closeSaveList();
        return;
    }
    m_saveListWindow->setItems(std::move(items));
}

void MainMenuState::closeSaveList()
{
    m_uiManager.popById(WindowId::SaveList);
    m_saveListWindow = nullptr;
    m_saveListSlotIndexes.clear();
    m_pendingDeleteSlotIndex = -1;
    if (m_mainMenuWindow)
    {
        m_mainMenuWindow->setVisible(true);
        // Rebuild only after an actual deletion: cancelling the save list must
        // leave the cursor on the row the player came from.
        if (m_mainMenuItemsDirty)
        {
            m_mainMenuItemsDirty = false;
            refreshMainMenuItems();
        }
    }
}

void MainMenuState::refreshMainMenuItems()
{
    if (!m_mainMenuWindow)
        return;

    // Continue is only offered while a resumable campaign save exists (a
    // battle-save-only queue can't be resumed from here). Focus is then set
    // explicitly: a rebuilt list keeps its previous row index, so leaving it
    // alone made the cursor land on whichever row inherited that index after
    // the save was deleted (Options, in the Load Game row's old slot).
    const bool canContinue = SaveManager::instance().latestCampaignSlot() >= 0;
    const bool hasAnySave = SaveManager::instance().hasSave();

    std::vector<ButtonMenuWindow::Item> items;
    if (canContinue)
        items.push_back(ButtonMenuWindow::Item{.id = ActionId::ContinueGame, .label = "Continue", .enabled = canContinue});
    const int newGameIndex = static_cast<int>(items.size());
    items.push_back(ButtonMenuWindow::Item{.id = ActionId::StartGame, .label = "New Game", .enabled = true});
    items.push_back(ButtonMenuWindow::Item{.id = ActionId::LoadGame, .label = "Load Game", .enabled = hasAnySave});
    items.push_back(ButtonMenuWindow::Item{.id = ActionId::OpenSettings, .label = "Options", .enabled = true});
    items.push_back(ButtonMenuWindow::Item{.id = ActionId::QuitGame, .label = "Quit", .enabled = true});
    m_mainMenuWindow->setItems(std::move(items));
    m_mainMenuWindow->setInitialSelectedIndex(canContinue ? 0 : newGameIndex);
}
