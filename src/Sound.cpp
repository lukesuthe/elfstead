#include "Sound.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>

#include "kestrel/Synth.h"

namespace elf {
using namespace ke;

namespace {

// ------------------------------------------------------------------------------------------------
// Instrument library: the patches the music and effects are built from.
// ------------------------------------------------------------------------------------------------

Patch warmPad() {
    Patch p;
    p.wave1 = Wave::Saw;
    p.wave2 = Wave::Saw;
    p.osc2Mix = 0.5f;
    p.osc2Cents = 7;
    p.unison = 2;
    p.unisonCents = 14;
    p.cutoff = 800;
    p.resonance = 0.1f;
    p.keyTrack = 0.3f;
    p.filterEnv = 1.0f;
    p.filterAdsr = {0.9f, 1.6f, 0.4f, 1.5f};
    p.amp = {0.7f, 1.0f, 0.8f, 1.6f};
    p.gain = 0.16f;
    return p;
}
Patch glassPad() {
    Patch p;
    p.wave1 = Wave::Triangle;
    p.wave2 = Wave::Sine;
    p.osc2Semis = 12;
    p.osc2Cents = 4;
    p.osc2Mix = 0.35f;
    p.unison = 2;
    p.unisonCents = 10;
    p.cutoff = 2200;
    p.keyTrack = 0.2f;
    p.amp = {1.1f, 1.0f, 0.8f, 2.4f};
    p.tremoloDepth = 0.15f;
    p.tremoloRate = 0.7f;
    p.gain = 0.2f;
    return p;
}
Patch pluck(float brightness, float gain = 0.45f) {
    Patch p;
    p.pluck = brightness;
    p.pluckSustain = 0.996f;
    p.cutoff = 3800;
    p.keyTrack = 0.3f;
    p.amp = {0.001f, 2.2f, 0.0f, 0.25f};
    p.gain = gain;
    return p;
}
Patch bell(float ratio = 3.5f, float index = 2.4f, float decay = 1.6f) {
    Patch p;
    p.wave1 = Wave::Sine;
    p.filter = FilterMode::Off;
    p.fmRatio = ratio;
    p.fmIndex = index;
    p.fmDecay = 3.0f;
    p.amp = {0.002f, decay, 0.0f, decay * 0.5f};
    p.gain = 0.3f;
    return p;
}
Patch marimba() {
    Patch p = bell(4.0f, 3.0f, 0.5f);
    p.fmDecay = 18.0f;
    p.gain = 0.42f;
    return p;
}
Patch flute(float gain = 0.28f) {
    Patch p;
    p.wave1 = Wave::Sine;
    p.wave2 = Wave::Triangle;
    p.osc2Semis = 12;
    p.osc2Cents = 0;
    p.osc2Mix = 0.15f;
    p.noise = 0.035f;
    p.cutoff = 3200;
    p.vibratoDepth = 0.15f;
    p.vibratoRate = 5.0f;
    p.vibratoDelay = 0.25f;
    p.amp = {0.07f, 0.2f, 0.85f, 0.25f};
    p.gain = gain;
    return p;
}
Patch softBass() {
    Patch p;
    p.wave1 = Wave::Triangle;
    p.sub = 0.45f;
    p.cutoff = 600;
    p.keyTrack = 0.0f;
    p.filterEnv = 1.2f;
    p.filterAdsr = {0.002f, 0.2f, 0.0f, 0.2f};
    p.amp = {0.006f, 0.5f, 0.6f, 0.15f};
    p.gain = 0.5f;
    return p;
}
Patch pluckBass() {
    Patch p = pluck(0.3f, 0.65f);
    p.cutoff = 1100;
    p.keyTrack = 0.0f;
    return p;
}
Patch chime() {
    Patch p = bell(7.0f, 1.0f, 0.9f);
    p.fmDecay = 6.0f;
    p.gain = 0.22f;
    return p;
}
Patch drone() {
    Patch p;
    p.wave1 = Wave::Saw;
    p.unison = 3;
    p.unisonCents = 9;
    p.cutoff = 320;
    p.keyTrack = 0.0f;
    p.amp = {2.0f, 1.0f, 0.9f, 3.0f};
    p.tremoloDepth = 0.15f;
    p.tremoloRate = 0.2f;
    p.gain = 0.13f;
    return p;
}
Patch oud() {
    Patch p = pluck(0.8f, 0.5f);
    p.pluckSustain = 0.994f;
    p.resonance = 0.25f;
    p.pitchEnv = 0.4f;
    p.pitchDecay = 20.0f;
    return p;
}
Patch kick() {
    Patch p;
    p.wave1 = Wave::Sine;
    p.filter = FilterMode::Off;
    p.pitchEnv = 24;
    p.pitchDecay = 35;
    p.amp = {0.001f, 0.28f, 0.0f, 0.1f};
    p.gain = 0.85f;
    return p;
}
Patch softSnare() {
    Patch p;
    p.wave1 = Wave::Triangle;
    p.noise = 0.8f;
    p.filter = FilterMode::BandPass;
    p.cutoff = 1800;
    p.resonance = 0.2f;
    p.keyTrack = 0.0f;
    p.pitchEnv = 12;
    p.pitchDecay = 40;
    p.amp = {0.001f, 0.13f, 0.0f, 0.08f};
    p.gain = 0.45f;
    return p;
}
Patch hat() {
    Patch p;
    p.wave1 = Wave::Noise;
    p.filter = FilterMode::HighPass;
    p.cutoff = 7000;
    p.keyTrack = 0.0f;
    p.amp = {0.001f, 0.045f, 0.0f, 0.03f};
    p.gain = 0.22f;
    return p;
}
Patch shaker() {
    Patch p = hat();
    p.filter = FilterMode::BandPass;
    p.cutoff = 5200;
    p.resonance = 0.3f;
    p.amp = {0.012f, 0.06f, 0.0f, 0.04f};
    return p;
}
Patch handDrum() {
    Patch p;
    p.wave1 = Wave::Sine;
    p.noise = 0.15f;
    p.cutoff = 900;
    p.keyTrack = 0.0f;
    p.pitchEnv = 7;
    p.pitchDecay = 25;
    p.amp = {0.001f, 0.25f, 0.0f, 0.1f};
    p.gain = 0.5f;
    return p;
}
Patch woodblock() {
    Patch p = bell(1.5f, 2.0f, 0.09f);
    p.fmDecay = 40.0f;
    p.gain = 0.35f;
    return p;
}

// ------------------------------------------------------------------------------------------------
// Music styles, one per mood.
// ------------------------------------------------------------------------------------------------

using PS = MusicStyle::PartSetup;
PS part(Patch p, float volume, float pan = 0.0f, float reverb = 0.3f, float delay = 0.0f, float note = 60.0f) {
    PS s;
    s.used = true;
    s.patch = p;
    s.volume = volume;
    s.pan = pan;
    s.reverb = reverb;
    s.delay = delay;
    s.note = note;
    return s;
}

std::vector<MusicStyle> makeStyles() {
    std::vector<MusicStyle> v(static_cast<std::size_t>(Mood::Count));
    const std::array<int, 7> ionian{0, 2, 4, 5, 7, 9, 11}, dorian{0, 2, 3, 5, 7, 9, 10}, lydian{0, 2, 4, 6, 7, 9, 11},
        aeolian{0, 2, 3, 5, 7, 8, 10}, phrygianDom{0, 1, 4, 5, 7, 8, 10};

    { // The title theme: the same piece every time (fixed seed), warm and hopeful.
        MusicStyle& s = v[static_cast<std::size_t>(Mood::Title)];
        s.name = "title";
        s.titles = {"ELFSTEAD"};
        s.root = 62;
        s.mode = ionian;
        s.bpmMin = s.bpmMax = 80;
        s.progressions = {{0, 5, 3, 4}, {3, 4, 2, 5}};
        s.energy = 0.55f;
        s.drums = 0.25f;
        s.arp = ArpShape::Up;
        s.bass = BassShape::RootFifth;
        s.part(MusicPart::Pad) = part(warmPad(), 0.7f, 0, 0.35f);
        s.part(MusicPart::Bass) = part(softBass(), 0.6f, 0, 0.1f);
        s.part(MusicPart::Arp) = part(pluck(0.55f), 0.45f, -0.35f, 0.3f, 0.25f);
        s.part(MusicPart::Lead) = part(bell(), 0.6f, 0.15f, 0.4f, 0.2f);
        s.part(MusicPart::Counter) = part(flute(0.22f), 0.45f, 0.35f, 0.35f);
        s.part(MusicPart::Chime) = part(chime(), 0.5f, 0, 0.6f, 0.3f);
        s.part(MusicPart::Perc) = part(shaker(), 0.4f, 0.3f, 0.15f, 0, 60);
    }
    { // Meadow: bright, bouncy, marimba over plucked strings, a light shuffle.
        MusicStyle& s = v[static_cast<std::size_t>(Mood::Meadow)];
        s.name = "meadow";
        s.titles = {"MORNING IN THE MEADOW", "CLOVER AND SUNLIGHT", "THE LONG GREEN HILL", "HONEYBEE ROUND"};
        s.root = 67;
        s.mode = ionian;
        s.bpmMin = 86;
        s.bpmMax = 98;
        s.swing = 0.12f;
        s.progressions = {{0, 3, 4, 0}, {0, 5, 3, 4}, {3, 4, 0, 5}, {0, 2, 3, 4}};
        s.energy = 0.65f;
        s.drums = 0.5f;
        s.arp = ArpShape::Broken;
        s.bass = BassShape::RootFifth;
        s.padOctave = 3;
        s.part(MusicPart::Pad) = part(warmPad(), 0.55f, 0, 0.3f);
        s.part(MusicPart::Bass) = part(softBass(), 0.6f);
        s.part(MusicPart::Arp) = part(pluck(0.6f), 0.45f, -0.4f, 0.25f, 0.2f);
        s.part(MusicPart::Lead) = part(marimba(), 0.65f, 0.15f, 0.3f, 0.15f);
        s.part(MusicPart::Counter) = part(flute(0.2f), 0.4f, 0.4f, 0.35f);
        s.part(MusicPart::Chime) = part(chime(), 0.45f, 0, 0.5f, 0.3f);
        s.part(MusicPart::Kick) = part(kick(), 0.55f, 0, 0.05f, 0, 36);
        s.part(MusicPart::Snare) = part(softSnare(), 0.4f, 0.1f, 0.15f, 0, 50);
        s.part(MusicPart::Hat) = part(hat(), 0.25f, 0.2f, 0.1f, 0, 90);
        s.part(MusicPart::Perc) = part(shaker(), 0.35f, -0.3f, 0.1f, 0, 60);
    }
    { // Whisperwood: modal and woody; flute over a drone and gentle hand drum.
        MusicStyle& s = v[static_cast<std::size_t>(Mood::Whisperwood)];
        s.name = "whisperwood";
        s.titles = {"UNDER THE WHISPERWOOD", "MOSS AND OLD ROOTS", "WHERE THE PATH BENDS"};
        s.root = 64;
        s.mode = dorian;
        s.bpmMin = 70;
        s.bpmMax = 80;
        s.progressions = {{0, 3, 0, 6}, {0, 6, 5, 3}, {3, 0, 6, 0}};
        s.energy = 0.45f;
        s.drums = 0.3f;
        s.arp = ArpShape::UpDown;
        s.bass = BassShape::Held;
        s.leadRest = 0.2f;
        s.part(MusicPart::Pad) = part(warmPad(), 0.5f, 0, 0.4f);
        s.part(MusicPart::Drone) = part(drone(), 0.5f, 0, 0.3f);
        s.part(MusicPart::Bass) = part(pluckBass(), 0.5f);
        s.part(MusicPart::Arp) = part(pluck(0.45f), 0.4f, 0.35f, 0.35f, 0.15f);
        s.part(MusicPart::Lead) = part(flute(), 0.65f, -0.1f, 0.45f, 0.15f);
        s.part(MusicPart::Counter) = part(bell(3.0f, 1.5f, 1.2f), 0.35f, 0.4f, 0.5f);
        s.part(MusicPart::Perc) = part(handDrum(), 0.5f, -0.2f, 0.2f, 0, 50);
    }
    { // Shroom Glade: lydian and a little magical; inharmonic bells, fast sparkly arpeggios, echoes.
        MusicStyle& s = v[static_cast<std::size_t>(Mood::ShroomGlade)];
        s.name = "glade";
        s.titles = {"VIOLET CAPS", "THE GLOWING RING", "SPORE DANCE"};
        s.root = 65;
        s.mode = lydian;
        s.bpmMin = 96;
        s.bpmMax = 106;
        s.progressions = {{0, 1, 0, 1}, {0, 1, 4, 3}, {3, 1, 0, 4}};
        s.sevenths = true;
        s.energy = 0.6f;
        s.drums = 0.45f;
        s.arp = ArpShape::Random;
        s.arpRate = 4.0f;
        s.bass = BassShape::Pulse;
        s.delayBeats = 0.75f;
        s.delayFeedback = 0.42f;
        s.part(MusicPart::Pad) = part(glassPad(), 0.55f, 0, 0.45f);
        s.part(MusicPart::Bass) = part(softBass(), 0.5f);
        s.part(MusicPart::Arp) = part(bell(2.0f, 1.2f, 0.4f), 0.35f, 0.3f, 0.3f, 0.35f);
        s.part(MusicPart::Lead) = part(bell(1.41f, 2.0f, 1.4f), 0.55f, -0.15f, 0.4f, 0.35f);
        s.part(MusicPart::Chime) = part(chime(), 0.5f, 0, 0.6f, 0.4f);
        s.part(MusicPart::Kick) = part(kick(), 0.45f, 0, 0.05f, 0, 36);
        s.part(MusicPart::Hat) = part(hat(), 0.3f, -0.2f, 0.15f, 0.2f, 90);
        s.part(MusicPart::Perc) = part(woodblock(), 0.4f, 0.35f, 0.25f, 0.2f, 79);
    }
    { // Amber Dunes: phrygian dominant; plucked lead with a bend, a drone, hand drums and shakers.
        MusicStyle& s = v[static_cast<std::size_t>(Mood::Dunes)];
        s.name = "dunes";
        s.titles = {"AMBER WIND", "CARAVAN OF ONE", "HEAT SHIMMER"};
        s.root = 62;
        s.mode = phrygianDom;
        s.bpmMin = 88;
        s.bpmMax = 100;
        s.swing = 0.15f;
        s.progressions = {{0, 1, 0, 6}, {0, 6, 5, 1}, {0, 3, 1, 0}};
        s.energy = 0.6f;
        s.drums = 0.7f;
        s.bass = BassShape::Pulse;
        s.leadOctave = 4;
        s.part(MusicPart::Drone) = part(drone(), 0.6f, 0, 0.3f);
        s.part(MusicPart::Pad) = part(glassPad(), 0.3f, 0, 0.4f);
        s.part(MusicPart::Bass) = part(pluckBass(), 0.55f);
        s.part(MusicPart::Lead) = part(oud(), 0.7f, 0.1f, 0.35f, 0.15f);
        s.part(MusicPart::Counter) = part(flute(0.2f), 0.4f, -0.4f, 0.4f);
        s.part(MusicPart::Kick) = part(handDrum(), 0.6f, 0, 0.1f, 0, 43);
        s.part(MusicPart::Snare) = part(handDrum(), 0.45f, 0.25f, 0.15f, 0, 55);
        s.part(MusicPart::Hat) = part(shaker(), 0.4f, -0.25f, 0.1f, 0, 60);
        s.part(MusicPart::Perc) = part(handDrum(), 0.35f, 0.4f, 0.15f, 0, 62);
    }
    { // Frostpeaks: slow, wide and glassy; bells in a big cold room, no drums.
        MusicStyle& s = v[static_cast<std::size_t>(Mood::Frostpeaks)];
        s.name = "frost";
        s.titles = {"BREATH ON THE GLASS", "WHITE SILENCE", "HIGH COLD STARS"};
        s.root = 57;
        s.mode = aeolian;
        s.bpmMin = 58;
        s.bpmMax = 66;
        s.progressions = {{0, 5, 2, 6}, {0, 3, 5, 4}, {5, 3, 0, 4}};
        s.energy = 0.3f;
        s.bass = BassShape::Held;
        s.leadRest = 0.3f;
        s.room = 0.95f;
        s.damping = 0.3f;
        s.part(MusicPart::Pad) = part(glassPad(), 0.65f, 0, 0.6f);
        s.part(MusicPart::Bass) = part(softBass(), 0.45f, 0, 0.2f);
        s.part(MusicPart::Arp) = part(chime(), 0.3f, 0.4f, 0.6f, 0.3f);
        s.part(MusicPart::Lead) = part(bell(3.5f, 1.8f, 2.4f), 0.6f, -0.15f, 0.6f, 0.25f);
        s.part(MusicPart::Chime) = part(chime(), 0.45f, 0, 0.7f, 0.3f);
    }
    { // Night: hushed dorian; flute over warm low chords, sparse plucks.
        MusicStyle& s = v[static_cast<std::size_t>(Mood::Night)];
        s.name = "night";
        s.titles = {"LANTERNLIGHT", "FIREFLY HOURS", "THE MOON OVER THE ROOF"};
        s.root = 57;
        s.mode = dorian;
        s.bpmMin = 62;
        s.bpmMax = 70;
        s.progressions = {{0, 3, 0, 4}, {0, 6, 3, 0}, {5, 3, 0, 6}};
        s.sevenths = true;
        s.energy = 0.3f;
        s.bass = BassShape::Held;
        s.padOctave = 3;
        s.part(MusicPart::Pad) = part(warmPad(), 0.6f, 0, 0.45f);
        s.part(MusicPart::Bass) = part(softBass(), 0.4f);
        s.part(MusicPart::Arp) = part(pluck(0.4f), 0.35f, 0.35f, 0.4f, 0.2f);
        s.part(MusicPart::Lead) = part(flute(0.25f), 0.6f, -0.1f, 0.5f, 0.15f);
        s.part(MusicPart::Chime) = part(chime(), 0.4f, 0, 0.6f, 0.3f);
    }
    { // Caves: low drone, far-off bells and long echoes.
        MusicStyle& s = v[static_cast<std::size_t>(Mood::Caves)];
        s.name = "caves";
        s.titles = {"DEEP STONE", "ECHOES BELOW", "THE QUIET VEIN"};
        s.root = 61;
        s.mode = aeolian;
        s.bpmMin = 50;
        s.bpmMax = 58;
        s.progressions = {{0, 5, 0, 4}, {0, 1, 0, 6}};
        s.energy = 0.2f;
        s.drums = 0.2f;
        s.bass = BassShape::Held;
        s.leadOctave = 4;
        s.leadRest = 0.45f;
        s.room = 0.97f;
        s.damping = 0.2f;
        s.delayBeats = 1.5f;
        s.delayFeedback = 0.45f;
        s.part(MusicPart::Drone) = part(drone(), 0.7f, 0, 0.4f);
        s.part(MusicPart::Pad) = part(glassPad(), 0.4f, 0, 0.6f);
        s.part(MusicPart::Lead) = part(bell(1.41f, 1.6f, 2.0f), 0.5f, 0.2f, 0.7f, 0.4f);
        s.part(MusicPart::Chime) = part(chime(), 0.35f, 0, 0.8f, 0.5f);
        s.part(MusicPart::Perc) = part(woodblock(), 0.25f, -0.4f, 0.7f, 0.3f, 67);
    }
    return v;
}

// ------------------------------------------------------------------------------------------------
// Sound effects: each one is a few synth layers.
// ------------------------------------------------------------------------------------------------

Patch noiseP(FilterMode mode, float cutoff, float resonance, float attack, float decay, float gain = 0.6f) {
    Patch p;
    p.wave1 = Wave::Noise;
    p.filter = mode;
    p.cutoff = cutoff;
    p.resonance = resonance;
    p.keyTrack = 0.0f;
    p.amp = {attack, decay, 0.0f, decay * 0.5f};
    p.gain = gain;
    return p;
}
Patch toneP(Wave w, float attack, float decay, float pitchEnv = 0, float gain = 0.6f) {
    Patch p;
    p.wave1 = w;
    p.filter = FilterMode::Off;
    p.pitchEnv = pitchEnv;
    p.pitchDecay = 30;
    p.amp = {attack, decay, 0.0f, decay * 0.5f};
    p.gain = gain;
    return p;
}
Patch held(Patch p, float sustain = 0.8f) {
    p.amp.sustain = sustain;
    return p;
}
Patch lp(Patch p, float cutoff, float res = 0.2f) {
    p.filter = FilterMode::LowPass;
    p.cutoff = cutoff;
    p.resonance = res;
    p.keyTrack = 0.0f;
    return p;
}
Patch bp(Patch p, float cutoff, float res = 0.4f) {
    p = lp(p, cutoff, res);
    p.filter = FilterMode::BandPass;
    return p;
}
Patch withGlide(Patch p, float semis) {
    p.glide = semis;
    return p;
}
Patch withVibrato(Patch p, float depth, float rate) {
    p.vibratoDepth = depth;
    p.vibratoRate = rate;
    p.vibratoDelay = 0.0f;
    return p;
}

std::shared_ptr<SoundBuffer> makeSfx(Sfx id) {
    using L = SoundLayer;
    switch (id) {
    case Sfx::DigSoil:
        return renderSound({L{noiseP(FilterMode::LowPass, 700, 0.1f, 0.002f, 0.12f), 0, 0, 0.02f},
                            L{toneP(Wave::Sine, 0.001f, 0.08f, 5, 0.7f), 90, 0, 0.02f},
                            L{noiseP(FilterMode::LowPass, 500, 0.1f, 0.002f, 0.08f, 0.4f), 0, 0.04f, 0.02f}});
    case Sfx::DigStone:
        return renderSound({L{noiseP(FilterMode::BandPass, 2400, 0.3f, 0.001f, 0.06f), 0, 0, 0.01f},
                            L{toneP(Wave::Triangle, 0.001f, 0.05f, 4, 0.5f), 420, 0, 0.01f},
                            L{noiseP(FilterMode::HighPass, 4500, 0.1f, 0.001f, 0.02f, 0.3f), 0, 0.005f, 0.005f}},
                           0.1f);
    case Sfx::DigWood:
        return renderSound({L{toneP(Wave::Triangle, 0.001f, 0.09f, 7, 0.7f), 190, 0, 0.02f},
                            L{noiseP(FilterMode::BandPass, 900, 0.4f, 0.001f, 0.07f, 0.5f), 0, 0, 0.02f}});
    case Sfx::DigPlant:
        return renderSound({L{noiseP(FilterMode::BandPass, 2200, 0.2f, 0.01f, 0.1f, 0.5f), 0, 0, 0.03f},
                            L{noiseP(FilterMode::BandPass, 2800, 0.2f, 0.01f, 0.08f, 0.4f), 0, 0.05f, 0.03f}});
    case Sfx::DigGlass: {
        const Patch g = bell(1.4f, 1.0f, 0.35f);
        return renderSound({L{noiseP(FilterMode::HighPass, 5000, 0.1f, 0.001f, 0.05f, 0.5f), 0, 0, 0.01f}, L{g, 2400, 0.005f, 0.02f},
                            L{g, 3150, 0.02f, 0.02f}, L{g, 4100, 0.04f, 0.02f}},
                           0.25f);
    }
    case Sfx::StepSoil: return renderSound({L{noiseP(FilterMode::LowPass, 500, 0.1f, 0.003f, 0.05f), 0, 0, 0.01f}});
    case Sfx::StepStone:
        return renderSound({L{noiseP(FilterMode::BandPass, 2000, 0.25f, 0.001f, 0.03f), 0, 0, 0.005f},
                            L{toneP(Wave::Triangle, 0.001f, 0.02f, 3, 0.3f), 520, 0, 0.005f}});
    case Sfx::StepWood:
        return renderSound({L{toneP(Wave::Triangle, 0.001f, 0.05f, 5, 0.6f), 230, 0, 0.01f},
                            L{noiseP(FilterMode::BandPass, 1000, 0.3f, 0.001f, 0.04f, 0.4f), 0, 0, 0.01f}});
    case Sfx::StepPlant: return renderSound({L{noiseP(FilterMode::BandPass, 1800, 0.2f, 0.006f, 0.06f), 0, 0, 0.02f}});
    case Sfx::Place:
        return renderSound({L{toneP(Wave::Triangle, 0.001f, 0.08f, 9, 0.7f), 140, 0, 0.02f},
                            L{noiseP(FilterMode::LowPass, 1200, 0.1f, 0.001f, 0.04f, 0.4f), 0, 0, 0.01f}});
    case Sfx::Pickup: {
        const Patch p = withGlide(bell(2.0f, 0.8f, 0.15f), 4);
        return renderSound({L{p, 880, 0, 0.06f}, L{withGlide(p, 3), 1320, 0.05f, 0.08f}}, 0.15f);
    }
    case Sfx::Hurt:
        return renderSound({L{lp(withGlide(held(toneP(Wave::Saw, 0.003f, 0.2f)), -10), 1500), 420, 0, 0.2f},
                            L{noiseP(FilterMode::BandPass, 1200, 0.2f, 0.001f, 0.08f, 0.4f), 0, 0, 0.02f}});
    case Sfx::Eat: {
        const Patch c = noiseP(FilterMode::BandPass, 1500, 0.3f, 0.002f, 0.06f);
        return renderSound({L{c, 0, 0, 0.02f}, L{c, 0, 0.15f, 0.02f}, L{c, 0, 0.3f, 0.02f}});
    }
    case Sfx::DoorOpen:
        return renderSound({L{bp(withVibrato(withGlide(held(toneP(Wave::Saw, 0.02f, 0.3f, 0, 0.5f)), 5), 0.4f, 18), 900, 0.6f), 210, 0, 0.26f},
                            L{toneP(Wave::Triangle, 0.001f, 0.1f, 8, 0.6f), 160, 0.22f, 0.02f}},
                           0.1f);
    case Sfx::DoorClose:
        return renderSound({L{bp(withVibrato(withGlide(held(toneP(Wave::Saw, 0.02f, 0.15f, 0, 0.35f)), -4), 0.4f, 18), 800, 0.6f), 300, 0, 0.12f},
                            L{toneP(Wave::Triangle, 0.001f, 0.12f, 8, 0.8f), 120, 0.1f, 0.02f},
                            L{noiseP(FilterMode::LowPass, 800, 0.1f, 0.001f, 0.06f, 0.4f), 0, 0.1f, 0.02f}},
                           0.1f);
    case Sfx::Splash: {
        const Patch bub = withGlide(toneP(Wave::Sine, 0.002f, 0.04f, 0, 0.3f), 12);
        return renderSound({L{noiseP(FilterMode::LowPass, 2500, 0.1f, 0.01f, 0.35f), 0, 0, 0.05f},
                            L{noiseP(FilterMode::HighPass, 3000, 0.1f, 0.005f, 0.2f, 0.35f), 0, 0, 0.03f}, L{bub, 520, 0.12f, 0.03f},
                            L{bub, 640, 0.2f, 0.03f}, L{bub, 450, 0.28f, 0.03f}});
    }
    case Sfx::Click: return renderSound({L{bell(2.0f, 0.5f, 0.025f), 1800, 0, 0.01f}});
    case Sfx::Craft:
        return renderSound({L{toneP(Wave::Triangle, 0.001f, 0.06f, 6, 0.5f), 200, 0, 0.01f}, L{bell(), 660, 0.05f, 0.05f}, L{bell(), 990, 0.14f, 0.05f}},
                           0.25f);
    case Sfx::Boar: {
        Patch g = lp(withVibrato(held(toneP(Wave::Saw, 0.04f, 0.2f, 0, 0.6f), 0.6f), 2.0f, 6.0f), 500, 0.3f);
        g.noise = 0.6f;
        return renderSound({L{g, 85, 0, 0.2f}, L{g, 78, 0.27f, 0.22f}});
    }
    case Sfx::Hen: {
        const Patch c = bp(withGlide(held(toneP(Wave::Square, 0.004f, 0.05f, 0, 0.5f), 0.6f), -5), 1200, 0.5f);
        return renderSound({L{c, 900, 0, 0.05f}, L{c, 900, 0.12f, 0.05f}, L{c, 1050, 0.24f, 0.07f}});
    }
    case Sfx::Woolhorn: {
        Patch b = bp(withGlide(withVibrato(held(toneP(Wave::Saw, 0.05f, 0.3f, 0, 0.6f), 0.7f), 0.7f, 11.0f), -2), 1100, 0.6f);
        b.amp.release = 0.15f;
        return renderSound({L{b, 330, 0, 0.5f}});
    }
    case Sfx::Hit:
        return renderSound({L{toneP(Wave::Triangle, 0.001f, 0.1f, 10, 0.7f), 110, 0, 0.02f},
                            L{noiseP(FilterMode::LowPass, 1500, 0.1f, 0.001f, 0.05f, 0.5f), 0, 0, 0.01f}});
    case Sfx::Faint: {
        const Patch f = withGlide(held(toneP(Wave::Triangle, 0.01f, 0.4f, 0, 0.5f), 0.7f), -12);
        return renderSound({L{f, 520, 0, 0.45f}, L{f, 390, 0.35f, 0.6f}}, 0.5f);
    }
    case Sfx::Pop: return renderSound({L{withGlide(held(toneP(Wave::Sine, 0.002f, 0.06f, 0, 0.6f), 0.5f), 18), 300, 0, 0.07f}});
    case Sfx::Count: break;
    }
    return nullptr;
}

void applyLevels(Ambience& amb, const AmbienceLevels& a) {
    amb.setLevel(Ambience::Wind, a.wind);
    amb.setLevel(Ambience::Water, a.water);
    amb.setLevel(Ambience::Leaves, a.leaves);
    amb.setLevel(Ambience::Birds, a.birds);
    amb.setLevel(Ambience::Insects, a.insects);
    amb.setLevel(Ambience::Drips, a.drips);
}

} // namespace

SoundBank::SoundBank() {
    sfx_.resize(static_cast<std::size_t>(Sfx::Count));
    for (std::size_t i = 0; i < sfx_.size(); ++i) sfx_[i] = makeSfx(static_cast<Sfx>(i));
    music_ = std::make_shared<MusicPlayer>(makeStyles(), static_cast<std::uint32_t>(std::chrono::steady_clock::now().time_since_epoch().count()));
    music_->setGap(25.0f, 70.0f);
    ambience_ = std::make_shared<Ambience>();
    audio_.playStream(music_, 0.9f, MusicGroup);
    audio_.playStream(ambience_, 0.8f, AmbienceGroup);
}

SoundBank::~SoundBank() = default;

float SoundBank::rand01() {
    rng_ = rng_ * 1664525u + 1013904223u;
    return (rng_ >> 8) * (1.0f / 16777216.0f);
}

void SoundBank::setVolumes(float sfx, float music) {
    audio_.setGroupVolume(SfxGroup, sfx);
    audio_.setGroupVolume(AmbienceGroup, sfx);
    audio_.setGroupVolume(MusicGroup, music);
}

void SoundBank::play(Sfx s, float volume, float pitchJitter, float pan) {
    const auto& b = sfx_[static_cast<std::size_t>(s)];
    if (!b || volume <= 0.001f) return;
    audio_.play(b, volume, 1.0f + (rand01() * 2 - 1) * pitchJitter, pan, SfxGroup);
}

void SoundBank::playAt(Sfx s, const ke::Vec3& where, const ke::Vec3& listener, const ke::Vec3& right, float volume) {
    const ke::Vec3 d = where - listener;
    const float dist = ke::length(d);
    if (dist > 40.0f) return;
    const float pan = dist > 0.01f ? ke::clampf(ke::dot(d, right) / dist, -1.0f, 1.0f) * 0.8f : 0.0f;
    play(s, volume / (1.0f + dist * 0.18f), 0.08f, pan);
}

void SoundBank::update(float dt, Mood mood, float intensity, const AmbienceLevels& a) {
    // A new mood must hold for a while before the music follows (less for the title and caves).
    if (mood != pending_) {
        pending_ = mood;
        pendingTime_ = 0;
    }
    pendingTime_ += dt;
    const float hold = (mood == Mood::Title || mood == Mood::Caves || !started_) ? 0.5f : 6.0f;
    if ((pending_ != wanted_ || !started_) && pendingTime_ >= hold) {
        wanted_ = pending_;
        started_ = true;
        const bool title = wanted_ == Mood::Title;
        music_->setFixedSeed(title ? 0x5EED1u : 0u);
        music_->setGap(title ? 2.0f : 25.0f, title ? 4.0f : 70.0f);
        music_->setMood(static_cast<int>(wanted_));
        if (title) music_->playNow();
    }
    intensity_ += (intensity - intensity_) * std::min(1.0f, dt * 0.5f);
    music_->setIntensity(intensity_);
    applyLevels(*ambience_, a);
}

const std::string& SoundBank::nowPlaying() const { return music_->playingTitle(); }

const char* SoundBank::moodName(Mood m) {
    static const char* names[] = {"title", "meadow", "whisperwood", "glade", "dunes", "frostpeaks", "night", "caves"};
    const int i = static_cast<int>(m);
    return i >= 0 && i < static_cast<int>(Mood::Count) ? names[i] : "?";
}

int SoundBank::dumpWavs(const std::string& dir) {
    int count = 0;
    for (std::size_t i = 0; i < sfx_.size(); ++i)
        count += writeWav((dir + "/sfx" + std::to_string(i) + ".wav").c_str(), *sfx_[i]) ? 1 : 0;
    // A full piece of every mood, rendered offline with fresh players.
    for (int m = 0; m < static_cast<int>(Mood::Count); ++m) {
        MusicPlayer player(makeStyles(), 1000u + static_cast<std::uint32_t>(m));
        player.setGap(600.0f, 600.0f);
        player.setMood(m);
        player.playNow();
        const auto t0 = std::chrono::steady_clock::now();
        const std::vector<float> pcm = player.renderOffline(80.0f);
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        std::printf("music %-12s %5.0f ms for 80 s (%.2f%% of one core)\n", moodName(static_cast<Mood>(m)), ms, ms / 800.0);
        count += writeWavStereo((dir + "/music_" + moodName(static_cast<Mood>(m)) + ".wav").c_str(), pcm) ? 1 : 0;
    }
    const struct {
        const char* name;
        AmbienceLevels l;
    } ambs[] = {{"day", {0.3f, 0.0f, 0.4f, 0.9f, 0.0f, 0.0f}}, {"night", {0.25f, 0.4f, 0.2f, 0.0f, 0.8f, 0.0f}}, {"cave", {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.9f}}};
    for (const auto& a : ambs) {
        Ambience amb(3);
        applyLevels(amb, a.l);
        count += writeWavStereo((dir + "/ambience_" + a.name + ".wav").c_str(), amb.renderOffline(20.0f)) ? 1 : 0;
    }
    return count;
}

} // namespace elf
