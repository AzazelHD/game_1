#include "scenes/rooms/RoomScene.h"

#include "config/GameConstants.h"
#include "engine/core/App.h"
#include "engine/input/Input.h"
#include "engine/input/KeyCode.h"
#include "engine/math/MathUtils.h"
#include "engine/renderer/FontManager.h"
#include "engine/renderer/Renderer.h"
#include "ui/kit/PanelKit.h"
#include "ui/kit/RoomBackdrop.h"
#include "ui/windows/ConfirmWindow.h"

RoomScene::RoomScene(StateMachine<Scene> &sm, Renderer *renderer, ThemeId theme, std::string title,
                     std::string subtitle)
    : m_sm(sm),
      m_renderer(renderer),
      m_theme(theme),
      m_title(std::move(title)),
      m_subtitle(std::move(subtitle))
{
}

void RoomScene::onEnter()
{
    if (!m_renderer)
        m_renderer = App::getRenderer();

    m_menu = std::make_unique<ButtonMenuWindow>(WindowId::RoomMenu);
    m_menu->setFont(FontManager::instance().get(FontRole::Heading));
    m_menu->setScrollable(false);
    m_menu->setPalette(&palette());
    m_menu->setDockRect(Rectf{0.0f, 0.0f, static_cast<float>(GameConstants::VIEW_W), static_cast<float>(GameConstants::VIEW_H)},
                        ButtonMenuWindow::DockStyle::Corner);
    m_menu->setEventEmitter([this](const UIEvent &event)
                            { m_menuEvents.push_back(event); });

    onRoomEnter();
    refreshMenu();

    m_transition.start({
        .transition = ScreenTransitions::FadeIn,
        .duration = 0.3f,
        .easing = easeInOut,
    });
}

void RoomScene::onExit()
{
    m_ui.clear();
    m_menuEvents.clear();
}

void RoomScene::refreshMenu()
{
    if (!m_menu)
        return;
    m_menu->setItems(menuItems());
    m_menu->setHintLine(m_menuHint);
}

void RoomScene::setMenuHint(const std::string &hint)
{
    m_menuHint = hint;
    if (m_menu)
        m_menu->setHintLine(m_menuHint);
}

void RoomScene::say(std::vector<DialogWindow::Line> lines)
{
    auto *dialog = m_ui.push<DialogWindow>(WindowId::RoomMessage);
    dialog->setFont(FontManager::instance().get(FontRole::Body));
    dialog->start(std::move(lines));
}

void RoomScene::say(const std::string &speaker, const std::string &text)
{
    say({DialogWindow::Line{.speaker = speaker, .text = text}});
}

void RoomScene::askConfirm(const std::string &prompt, ConfirmWindow::DefaultChoice defaultChoice)
{
    auto *confirm = m_ui.push<ConfirmWindow>(WindowId::RoomConfirm, defaultChoice);
    confirm->setFont(FontManager::instance().get(FontRole::Heading));
    confirm->setButtonFont(FontManager::instance().get(FontRole::Body));
    confirm->setPrompt(prompt);
}

void RoomScene::leave()
{
    if (m_leaving)
        return;
    m_leaving = true;
    m_transition.start({
        .transition = ScreenTransitions::FadeOut,
        .duration = 0.25f,
        .easing = easeInOut,
        .onComplete = [this]()
        { m_sm.pop(); },
    });
}

void RoomScene::handleInput()
{
    if (m_transition.isActive() || m_leaving)
        return;

    const Input &input = Input::instance();
    if (!m_ui.empty())
        m_ui.handleInput(input);
    else if (m_menu)
        m_menu->handleInput(input);

    processEvents();
}

void RoomScene::update(float dt)
{
    if (m_transition.isActive())
    {
        m_transition.update(dt);
        return;
    }

    m_ui.update(dt);
    if (m_menu)
        m_menu->update(dt);
    processEvents();
}

void RoomScene::processEvents()
{
    std::vector<UIEvent> menuEvents;
    menuEvents.swap(m_menuEvents);
    for (const UIEvent &event : menuEvents)
    {
        if (event.type == UIEventType::ActionSelected)
            onMenuAction(event.actionId);
        else if (event.type == UIEventType::ActionCanceled)
            onMenuBack();
    }

    for (const UIEvent &event : m_ui.drainEvents())
    {
        if (event.windowId == WindowId::RoomMessage && event.type == UIEventType::DialogFinished)
            m_ui.popById(WindowId::RoomMessage);
        else if (event.windowId == WindowId::RoomConfirm && event.type == UIEventType::ConfirmResult)
            m_ui.popById(WindowId::RoomConfirm);

        onOverlayEvent(event);
    }
}

void RoomScene::render(float /*alpha*/)
{
    if (!m_renderer)
        return;

    m_renderer->clear(palette().gradientTop);
    RoomBackdrop::render(*m_renderer, FontManager::instance().get(FontRole::Title),
                         FontManager::instance().get(FontRole::Body), m_title, m_subtitle, palette(),
                         static_cast<float>(GameConstants::VIEW_W), static_cast<float>(GameConstants::VIEW_H));

    const std::string status = statusText();
    if (!status.empty())
        PanelKit::drawChip(*m_renderer, FontManager::instance().get(FontRole::Body),
                           Rectf{static_cast<float>(GameConstants::VIEW_W) - 44.0f - 200.0f, 44.0f, 200.0f, 36.0f},
                           status, palette());

    if (m_ui.empty() && m_menu)
        m_menu->render(m_renderer);
    m_ui.render(m_renderer);

    m_transition.render(m_renderer, GameConstants::VIEW_W, GameConstants::VIEW_H);
}
