// All of Elfstead's sound comes from the Kestrel synthesiser (kestrel/Synth.h, kestrel/Music.h):
// the effects are built from layered synth patches when the game starts, the music is composed live
// by the engine's MusicPlayer in a mood picked from where you are, and the Ambience stream adds wind,
// water, leaves, birds, crickets and cave drips.
#pragma once
#include <array>
#include <memory>
#include <string>
#include <vector>

#include "kestrel/Audio.h"
#include "kestrel/Math.h"
#include "kestrel/Music.h"

namespace elf {

enum class Sfx {
    DigSoil, DigStone, DigWood, DigPlant, DigGlass,
    StepSoil, StepStone, StepWood, StepPlant,
    Place, Pickup, Hurt, Eat, DoorOpen, DoorClose, Splash, Click, Craft,
    Boar, Hen, Woolhorn, Hit, Faint, Pop,
    Count
};

// Music moods (each is a MusicStyle in Sound.cpp).
enum class Mood { Title, Meadow, Whisperwood, ShroomGlade, Dunes, Frostpeaks, Night, Caves, Count };

struct AmbienceLevels {
    float wind = 0, water = 0, leaves = 0, birds = 0, insects = 0, drips = 0;
};

class SoundBank {
public:
    static constexpr int SfxGroup = 0, MusicGroup = 1, AmbienceGroup = 2;

    SoundBank();
    ~SoundBank();

    bool available() const { return audio_.available(); }
    void setVolumes(float sfx, float music);

    void play(Sfx s, float volume = 1.0f, float pitchJitter = 0.08f, float pan = 0.0f);
    // A sound coming from somewhere in the world: quieter with distance, panned left/right.
    void playAt(Sfx s, const ke::Vec3& where, const ke::Vec3& listener, const ke::Vec3& listenerRight, float volume = 1.0f);

    // Call every frame with what the player is surrounded by. The mood only switches once it has
    // been the same for a few seconds, so walking along a biome border doesn't churn the music.
    void update(float dt, Mood mood, float intensity, const AmbienceLevels& ambience);
    const std::string& nowPlaying() const;
    static const char* moodName(Mood m);

    // Writes every effect, a stretch of every mood's music and three ambiences as .wav files.
    int dumpWavs(const std::string& dir);

private:
    ke::Audio audio_;
    std::vector<std::shared_ptr<ke::SoundBuffer>> sfx_;
    std::shared_ptr<ke::MusicPlayer> music_;
    std::shared_ptr<ke::Ambience> ambience_;
    Mood wanted_ = Mood::Title, pending_ = Mood::Title;
    float pendingTime_ = 0, intensity_ = 0;
    bool started_ = false;
    unsigned rng_ = 12345;
    float rand01();
};

} // namespace elf
