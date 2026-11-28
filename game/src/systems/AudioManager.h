#pragma once

#include <string>
#include <unordered_map>

struct MIX_Mixer;
struct MIX_Track;
struct MIX_Audio;

class AudioManager
{
public:
    static AudioManager &instance();
    bool initialize();
    void shutdown();
    void setVolumes(float master, float music);
    bool playEffect(const std::string &path);
    bool playMusic(const std::string &path);
    void stopMusic();

private:
    MIX_Audio *load(const std::string &path);
    MIX_Mixer *m_mixer = nullptr;
    MIX_Track *m_music = nullptr;
    std::unordered_map<std::string, MIX_Audio *> m_audio;
    bool m_initialized = false;
    float m_masterVolume = 1.f;
    float m_musicVolume = 1.f;
};
