#include "ui/UIKeyRepeat.h"

void UIKeyRepeat::start(float initialDelaySeconds, float intervalSeconds)
{
    m_initialDelay = initialDelaySeconds;
    m_interval = intervalSeconds;
}

void UIKeyRepeat::reset()
{
    m_wasDown = false;
    m_heldFor = 0.f;
    m_sinceLastFire = 0.f;
}

bool UIKeyRepeat::tick(float dt, bool isCurrentlyDown)
{
    // Key released: clear state, wait for next down-edge.
    if (!isCurrentlyDown)
    {
        m_wasDown = false;
        m_heldFor = 0.f;
        m_sinceLastFire = 0.f;
        return false;
    }

    // Down-edge: fire immediately and start the hold timers.
    if (!m_wasDown)
    {
        m_wasDown = true;
        m_heldFor = 0.f;
        m_sinceLastFire = 0.f;
        return true;
    }

    if (m_initialDelay <= 0.f || m_interval <= 0.f)
        return false;

    const float previousHeld = m_heldFor;
    m_heldFor += dt;
    if (m_heldFor < m_initialDelay)
        return false;

    if (previousHeld < m_initialDelay)
    {
        m_sinceLastFire = 0.f;
        return true;
    }

    m_sinceLastFire += dt;
    if (m_sinceLastFire >= m_interval)
    {
        m_sinceLastFire = 0.f;
        return true;
    }
    return false;
}
