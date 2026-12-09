// Kestrel generative music and ambience, played live through the synthesiser (Synth.h).
//
// MusicPlayer composes as it plays, one bar ahead, from a MusicStyle: a key and mode, tempo,
// chord progressions, instruments for each part and how busy it likes to be. Each piece gets a
// song form (intro, A, B, A', sometimes a breakdown, outro), a melody built from a motif that is
// repeated, answered and varied, voice-led chords, a bass line, arpeggios, a counter-melody,
// percussion with fills, and little chimes. Nothing is pre-rendered, so it costs almost no memory.
//
// The game steers it with setMood() (which style to play next; a change ends the current piece
// gracefully at the next bar) and setIntensity() (0..1: more parts, busier rhythms, drums).
//
// Ambience layers natural background sound: wind, water, rustling leaves, birdsong, crickets and
// cave drips, each faded in and out with setLevel().
#pragma once
#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "kestrel/Synth.h"

namespace ke {

enum class MusicPart : int { Pad, Bass, Arp, Lead, Counter, Chime, Drone, Kick, Snare, Hat, Perc, Count };
constexpr int MusicPartCount = static_cast<int>(MusicPart::Count);

enum class ArpShape : std::uint8_t { Up, UpDown, Broken, Random };
enum class BassShape : std::uint8_t { Held, RootFifth, Pulse, Walk };

struct MusicStyle {
    std::string name;                 // e.g. "meadow"
    std::vector<std::string> titles;  // a piece takes one of these as its title
    int root = 62;                    // MIDI note of the key's tonic
    std::array<int, 7> mode{0, 2, 4, 5, 7, 9, 11};
    float bpmMin = 80, bpmMax = 92;
    float swing = 0.0f;               // 0..0.33: how late the off-beat eighths fall
    std::vector<std::vector<int>> progressions{{0, 5, 3, 4}}; // chord roots (scale degrees), one per bar
    bool sevenths = false;            // add the seventh to chords
    float energy = 0.5f;              // 0..1 how busy the style is
    float drums = 0.0f;               // 0..1 how much percussion it wants
    ArpShape arp = ArpShape::Up;
    float arpRate = 2.0f;             // arpeggio notes per beat (2 or 4)
    BassShape bass = BassShape::RootFifth;
    int padOctave = 4, bassOctave = 2, arpOctave = 4, leadOctave = 5;
    float leadRest = 0.15f;           // chance of a rest instead of a note in the melody
    float room = 0.8f, damping = 0.5f; // reverb
    float delayBeats = 0.75f, delayFeedback = 0.3f;

    struct PartSetup {
        bool used = false;
        Patch patch;
        float volume = 0.6f, pan = 0.0f, reverb = 0.3f, delay = 0.0f;
        float note = 60.0f; // pitch (MIDI) for the percussion parts
    };
    std::array<PartSetup, MusicPartCount> parts{};
    PartSetup& part(MusicPart p) { return parts[static_cast<std::size_t>(p)]; }
    const PartSetup& part(MusicPart p) const { return parts[static_cast<std::size_t>(p)]; }
};

class MusicPlayer : public AudioStream {
public:
    explicit MusicPlayer(std::vector<MusicStyle> styles, std::uint32_t seed = 1);
    ~MusicPlayer() override;

    // --- Game thread (all thread-safe) ---
    void setMood(int style);            // style to play; -1 = none (finish and stay quiet)
    void setIntensity(float x);         // 0..1
    void setGap(float minSeconds, float maxSeconds); // quiet time between pieces
    void playNow();                     // skip the current quiet stretch
    void setFixedSeed(std::uint32_t s); // 0 = random pieces; otherwise every piece is the same one
    int playingStyle() const { return playingStyle_.load(); }   // -1 while quiet
    const std::string& playingTitle() const;                    // "" while quiet
    const std::vector<MusicStyle>& styles() const { return styles_; }

    // --- Audio thread ---
    void render(float* out, int frames) override;
    // Offline: render `seconds` of music into interleaved stereo (for tests and previews).
    std::vector<float> renderOffline(float seconds);

private:
    class Rack;
    friend class Rack;
    void compose(std::uint64_t blockStart, int frames);
    void startPiece(int style, std::uint64_t at);
    void composeBar(std::uint64_t barStart);
    void endPieceSoon();

    struct Section {
        enum Kind : std::uint8_t { Intro, A, B, Breakdown, Outro } kind;
        int bars;
        float energy;
        int progression;
    };
    struct MotifNote {
        float beat, len; // in beats from the motif start
        int degree;      // scale degree (relative to tonic), or rest when rest == true
        bool rest;
    };

    std::vector<MotifNote> makeMotif(SynthRandom& r, int startDegree, int bars, float density) const;
    int chordAt(int bar) const;
    int degreeToMidi(int degree, int octave) const;
    int snapToChord(int degree, int chordRoot) const;

    std::vector<MusicStyle> styles_;
    std::unique_ptr<Rack> rack_;
    std::atomic<int> mood_{-1}, playingStyle_{-1}, titleIndex_{-1};
    std::atomic<float> intensity_{0.0f}, gapMin_{30.0f}, gapMax_{90.0f};
    std::atomic<bool> skipGap_{false};
    std::atomic<std::uint32_t> fixedSeed_{0};
    std::string empty_;

    // Composer state (audio thread only).
    SynthRandom rng_, seedRng_;
    std::uint32_t pieceSeed_ = 0;
    int style_ = -1;
    bool playing_ = false, ending_ = false;
    std::uint64_t nextBarAt_ = 0, quietUntil_ = 0;
    double samplesPerBeat_ = 22050;
    int bar_ = 0, totalBars_ = 0;
    std::vector<Section> form_;
    std::vector<int> sectionOfBar_, barInSection_;
    std::vector<std::vector<int>> progs_;
    std::vector<MotifNote> motifA_, motifB_;
    std::array<int, 4> lastVoicing_{};
    int lastLead_ = 0, lastCounter_ = 0;
    float energySmooth_ = 0.5f;
};

class Ambience : public AudioStream {
public:
    enum Layer { Wind, Water, Leaves, Birds, Insects, Drips, LayerCount };

    explicit Ambience(std::uint32_t seed = 7);
    void setLevel(Layer layer, float level); // 0..1, glides there over a couple of seconds (thread-safe)

    void render(float* out, int frames) override;
    std::vector<float> renderOffline(float seconds);

private:
    void schedule(int frames);
    SynthRack rack_;
    std::array<std::atomic<float>, LayerCount> target_{};
    std::array<float, LayerCount> level_{};
    SynthRandom rng_;
    // Continuous noise beds.
    SvfFilter windL_, windR_, waterL_, waterR_, leafL_, leafR_;
    float windCut_ = 500, windGust_ = 0.5f, windGustTarget_ = 0.5f, waterPhase_ = 0, leafEnv_ = 0;
    int control_ = 0;
    // Event timers, in samples.
    double birdWait_ = 0, insectWait_ = 0, dripWait_ = 0, bubbleWait_ = 0;
    struct Cricket {
        float hz, pan, interval;
    };
    std::array<Cricket, 4> crickets_{};
    std::array<double, 4> cricketWait_{};
};

} // namespace ke
