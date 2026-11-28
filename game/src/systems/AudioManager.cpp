#include "systems/AudioManager.h"

#include <SDL3/SDL.h>
#include <SDL3_mixer/SDL_mixer.h>

#include <algorithm>

AudioManager &AudioManager::instance()
{
    static AudioManager manager;
    return manager;
}

bool AudioManager::initialize()
{
    if (m_initialized)
        return m_mixer != nullptr;
    if (!MIX_Init())
    {
        SDL_LogError(SDL_LOG_CATEGORY_AUDIO, "Audio initialization failed: %s", SDL_GetError());
        return false;
    }
    m_initialized = true;
    m_mixer = MIX_CreateMixerDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, nullptr);
    if (!m_mixer)
    {
        SDL_LogError(SDL_LOG_CATEGORY_AUDIO, "Audio device failed: %s", SDL_GetError());
        shutdown();
        return false;
    }
    m_music = MIX_CreateTrack(m_mixer);
    if (!m_music)
    {
        SDL_LogError(SDL_LOG_CATEGORY_AUDIO, "Music track failed: %s", SDL_GetError());
        shutdown();
        return false;
    }
    setVolumes(m_masterVolume, m_musicVolume);
    return true;
}

void AudioManager::shutdown()
{
    if (m_music)
        MIX_DestroyTrack(m_music);
    m_music = nullptr;
    if (m_mixer)
        MIX_DestroyMixer(m_mixer);
    m_mixer = nullptr;
    for (const auto &entry : m_audio)
        MIX_DestroyAudio(entry.second);
    m_audio.clear();
    if (m_initialized)
        MIX_Quit();
    m_initialized = false;
}

void AudioManager::setVolumes(float master, float music)
{
    m_masterVolume = std::clamp(master, 0.f, 1.f);
    m_musicVolume = std::clamp(music, 0.f, 1.f);
    if (m_mixer && !MIX_SetMixerGain(m_mixer, m_masterVolume))
        SDL_LogError(SDL_LOG_CATEGORY_AUDIO, "Master volume failed: %s", SDL_GetError());
    if (m_music && !MIX_SetTrackGain(m_music, m_musicVolume))
        SDL_LogError(SDL_LOG_CATEGORY_AUDIO, "Music volume failed: %s", SDL_GetError());
}

MIX_Audio *AudioManager::load(const std::string &path)
{
    if (!m_mixer)
    {
        SDL_LogError(SDL_LOG_CATEGORY_AUDIO, "Cannot play %s: audio is unavailable", path.c_str());
        return nullptr;
    }
    const auto found = m_audio.find(path);
    if (found != m_audio.end())
        return found->second;
    MIX_Audio *audio = MIX_LoadAudio(m_mixer, path.c_str(), true);
    if (!audio)
        SDL_LogError(SDL_LOG_CATEGORY_AUDIO, "Cannot load %s: %s", path.c_str(), SDL_GetError());
    else
        m_audio.emplace(path, audio);
    return audio;
}

bool AudioManager::playEffect(const std::string &path)
{
    MIX_Audio *audio = load(path);
    if (!audio)
        return false;
    if (MIX_PlayAudio(m_mixer, audio))
        return true;
    SDL_LogError(SDL_LOG_CATEGORY_AUDIO, "Cannot play %s: %s", path.c_str(), SDL_GetError());
    return false;
}

bool AudioManager::playMusic(const std::string &path)
{
    MIX_Audio *audio = load(path);
    if (!audio)
        return false;
    SDL_PropertiesID options = SDL_CreateProperties();
    if (!options)
    {
        SDL_LogError(SDL_LOG_CATEGORY_AUDIO, "Cannot create music options: %s", SDL_GetError());
        return false;
    }
    const bool success = SDL_SetNumberProperty(options, MIX_PROP_PLAY_LOOPS_NUMBER, -1) &&
                         MIX_SetTrackAudio(m_music, audio) && MIX_PlayTrack(m_music, options);
    if (!success)
        SDL_LogError(SDL_LOG_CATEGORY_AUDIO, "Cannot play music %s: %s", path.c_str(), SDL_GetError());
    SDL_DestroyProperties(options);
    return success;
}

void AudioManager::stopMusic()
{
    if (m_music && !MIX_StopTrack(m_music, 0))
        SDL_LogError(SDL_LOG_CATEGORY_AUDIO, "Cannot stop music: %s", SDL_GetError());
}
