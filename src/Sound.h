// Every sound in Elfstead is synthesised at startup: block and creature effects, and a small set of
// original generative music pieces (composed by code in a background thread).
#pragma once
#include <atomic>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "kestrel/Audio.h"
#include "kestrel/Math.h"

namespace elf {

enum class Sfx {
    DigSoil, DigStone, DigWood, DigPlant, DigGlass,
    StepSoil, StepStone, StepWood, StepPlant,
    Place, Pickup, Hurt, Eat, DoorOpen, DoorClose, Splash, Click, Craft,
    Boar, Hen, Woolhorn, Hit, Faint, Pop,
    Count
};

class SoundBank {
public:
    static constexpr int SfxGroup = 0, MusicGroup = 1;

    SoundBank();
    ~SoundBank();

    bool available() const { return audio_.available(); }
    void setVolumes(float sfx, float music);

    void play(Sfx s, float volume = 1.0f, float pitchJitter = 0.08f, float pan = 0.0f);
    // A sound coming from somewhere in the world: quieter with distance, panned left/right.
    void playAt(Sfx s, const ke::Vec3& where, const ke::Vec3& listener, const ke::Vec3& listenerRight, float volume = 1.0f);

    // Starts a piece now and then. `night` picks the gentler piece. Call every frame.
    void updateMusic(float dt, bool night);
    void stopMusic();
    const char* nowPlaying() const;
    // Writes every effect and piece of music as .wav files into `dir` (waits for the music).
    int dumpWavs(const std::string& dir);

private:
    ke::Audio audio_;
    std::vector<std::shared_ptr<ke::SoundBuffer>> sfx_;
    std::vector<std::shared_ptr<ke::SoundBuffer>> music_;
    std::atomic<bool> musicReady_{false};
    std::thread composer_;
    int musicVoice_ = 0, lastPiece_ = -1, current_ = -1;
    float musicGap_ = 6.0f, musicVolume_ = 0.5f;
    unsigned rng_ = 12345;
    float rand01();
};

} // namespace elf
