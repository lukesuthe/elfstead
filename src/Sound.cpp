#include "Sound.h"

#include <algorithm>
#include <cmath>
#include <chrono>
#include <cstdint>
#include <cstdio>

namespace elf {
using ke::SoundBuffer;

namespace {

constexpr int SR = 44100;
constexpr float TAU = 6.2831853f;

struct Rng {
    std::uint32_t s;
    explicit Rng(std::uint32_t seed) : s(seed * 2654435761u + 1) {}
    float next() { // [0,1)
        s ^= s << 13;
        s ^= s >> 17;
        s ^= s << 5;
        return (s >> 8) * (1.0f / 16777216.0f);
    }
    float bi() { return next() * 2.0f - 1.0f; }
    int range(int n) { return static_cast<int>(next() * n) % n; }
};

std::shared_ptr<SoundBuffer> buffer(float seconds) {
    auto b = std::make_shared<SoundBuffer>();
    b->samples.assign(static_cast<std::size_t>(seconds * SR), 0.0f);
    return b;
}

void normalize(SoundBuffer& b, float peak) {
    float m = 1e-6f;
    for (float v : b.samples) m = std::max(m, std::fabs(v));
    for (float& v : b.samples) v *= peak / m;
    // Short fades so nothing clicks.
    const std::size_t n = b.samples.size(), f = std::min<std::size_t>(n / 4, 64);
    for (std::size_t i = 0; i < f; ++i) {
        b.samples[i] *= static_cast<float>(i) / f;
        b.samples[n - 1 - i] *= static_cast<float>(i) / f;
    }
}

// Filtered noise burst: `lp` and `hp` are one-pole coefficients (0..1, higher = more of the band kept).
std::shared_ptr<SoundBuffer> noiseHit(float seconds, float decay, float lp, float hp, std::uint32_t seed, float tone = 0, float toneHz = 0) {
    auto b = buffer(seconds);
    Rng r(seed);
    float l1 = 0, l2 = 0, l3 = 0, hpOut = 0, prev = 0;
    for (std::size_t i = 0; i < b->samples.size(); ++i) {
        const float t = static_cast<float>(i) / SR;
        // Three gentle low-passes in a row, then a high-pass: `lp` and `hp` set the band (0..1).
        l1 += (r.bi() - l1) * lp;
        l2 += (l1 - l2) * lp;
        l3 += (l2 - l3) * lp;
        hpOut = (1.0f - hp * 0.5f) * (hpOut + l3 - prev);
        prev = l3;
        float v = hpOut * std::exp(-t * decay);
        if (tone > 0) v += tone * 0.15f * std::sin(TAU * toneHz * t * (1.0f - t * 0.8f)) * std::exp(-t * decay * 1.3f);
        b->samples[i] = v;
    }
    normalize(*b, 0.9f);
    return b;
}

std::shared_ptr<SoundBuffer> sweep(float seconds, float f0, float f1, float decay, float square, float vibrato = 0) {
    auto b = buffer(seconds);
    float phase = 0;
    for (std::size_t i = 0; i < b->samples.size(); ++i) {
        const float t = static_cast<float>(i) / SR, k = t / seconds;
        const float f = f0 + (f1 - f0) * k + vibrato * std::sin(TAU * 7.0f * t) * f0 * 0.04f;
        phase += TAU * f / SR;
        float v = std::sin(phase);
        if (square > 0) v = v * (1 - square) + square * (v > 0 ? 0.6f : -0.6f);
        b->samples[i] = v * std::exp(-t * decay) * std::min(1.0f, t * 200.0f);
    }
    normalize(*b, 0.8f);
    return b;
}

std::shared_ptr<SoundBuffer> mixOf(std::initializer_list<std::shared_ptr<SoundBuffer>> parts, std::initializer_list<float> offsets) {
    float len = 0;
    auto off = offsets.begin();
    for (const auto& p : parts) len = std::max(len, p->seconds() + *off++);
    auto b = buffer(len);
    off = offsets.begin();
    for (const auto& p : parts) {
        const std::size_t o = static_cast<std::size_t>(*off++ * SR);
        for (std::size_t i = 0; i < p->samples.size() && o + i < b->samples.size(); ++i) b->samples[o + i] += p->samples[i];
    }
    normalize(*b, 0.85f);
    return b;
}

// Creature voices.
std::shared_ptr<SoundBuffer> grunt() { // a low, snuffly double grunt
    auto b = buffer(0.55f);
    Rng r(7);
    float ph = 0, n = 0;
    for (std::size_t i = 0; i < b->samples.size(); ++i) {
        const float t = static_cast<float>(i) / SR;
        const float env = std::max(0.0f, std::sin(TAU * t / 0.5f * 1.0f)) * (t < 0.25f ? 1.0f : 0.7f);
        ph += TAU * (85.0f + 25.0f * std::sin(TAU * 3.0f * t)) / SR;
        n += (r.bi() - n) * 0.15f;
        const float saw = std::fmod(ph / TAU, 1.0f) * 2 - 1;
        b->samples[i] = (saw * 0.6f + n * 1.4f) * env;
    }
    float lp = 0;
    for (float& v : b->samples) v = lp += (v - lp) * 0.12f;
    normalize(*b, 0.8f);
    return b;
}
std::shared_ptr<SoundBuffer> cluck() { // three quick chirps
    auto c = sweep(0.07f, 900, 620, 30, 0.5f);
    auto d = sweep(0.09f, 1050, 700, 25, 0.5f);
    return mixOf({c, c, d}, {0.0f, 0.12f, 0.24f});
}
std::shared_ptr<SoundBuffer> bleat() { // a wavering, nasal call
    auto b = buffer(0.75f);
    float ph = 0;
    for (std::size_t i = 0; i < b->samples.size(); ++i) {
        const float t = static_cast<float>(i) / SR;
        const float f = 330.0f * (1.0f + 0.06f * std::sin(TAU * 11.0f * t)) * (1.0f - t * 0.15f);
        ph += TAU * f / SR;
        float v = 0;
        for (int hn = 1; hn <= 6; ++hn) v += std::sin(ph * hn) / hn * (hn == 3 || hn == 4 ? 1.6f : 1.0f);
        b->samples[i] = v * std::min(1.0f, t * 12.0f) * std::exp(-t * 2.5f);
    }
    normalize(*b, 0.75f);
    return b;
}

// ------------------------------------------------------------------------------------------------
// Music: original pieces composed by rules (scale, chord progression, motif and variation).
// ------------------------------------------------------------------------------------------------

struct Composer {
    std::vector<float> out;
    explicit Composer(float seconds) : out(static_cast<std::size_t>(seconds * SR), 0.0f) {}

    void add(std::size_t at, float v) {
        if (at < out.size()) out[at] += v;
    }

    void pluck(float start, float freq, float vol, std::uint32_t seed) {
        const int period = std::max(2, static_cast<int>(SR / freq));
        std::vector<float> line(static_cast<std::size_t>(period));
        Rng r(seed);
        float lp = 0;
        float lp2 = 0;
        for (float& v : line) {
            lp += (r.bi() - lp) * 0.35f;
            v = lp2 += (lp - lp2) * 0.35f;
        }
        const std::size_t s0 = static_cast<std::size_t>(start * SR), n = static_cast<std::size_t>(2.4f * SR);
        for (std::size_t i = 0; i < n; ++i) {
            const std::size_t k = i % period, k1 = (i + 1) % period;
            const float v = line[k];
            line[k] = (v + line[k1]) * 0.5f * 0.996f;
            add(s0 + i, v * vol * (i < n - 2000 ? 1.0f : (n - i) / 2000.0f));
        }
    }
    void bell(float start, float freq, float vol, float decay = 2.2f) {
        const std::size_t s0 = static_cast<std::size_t>(start * SR), n = static_cast<std::size_t>(3.0f * SR);
        for (std::size_t i = 0; i < n; ++i) {
            const float t = static_cast<float>(i) / SR;
            const float v = std::sin(TAU * freq * t) * std::exp(-t * decay) + 0.35f * std::sin(TAU * freq * 2.01f * t) * std::exp(-t * decay * 1.8f) +
                            0.18f * std::sin(TAU * freq * 3.98f * t) * std::exp(-t * decay * 3.0f);
            add(s0 + i, v * vol * std::min(1.0f, t * 300.0f));
        }
    }
    void pad(float start, float dur, float freq, float vol) {
        const float rel = 1.6f, att = 0.9f;
        const std::size_t s0 = static_cast<std::size_t>(start * SR), n = static_cast<std::size_t>((dur + rel) * SR);
        for (std::size_t i = 0; i < n; ++i) {
            const float t = static_cast<float>(i) / SR;
            float env = std::min(1.0f, t / att);
            if (t > dur) env *= std::max(0.0f, 1.0f - (t - dur) / rel);
            const float v = std::sin(TAU * freq * 0.997f * t) + std::sin(TAU * freq * 1.003f * t) + 0.3f * std::sin(TAU * freq * 2.0f * t + 1.0f);
            add(s0 + i, v * vol * env * 0.5f);
        }
    }
    void flute(float start, float dur, float freq, float vol, std::uint32_t seed) {
        Rng r(seed);
        const std::size_t s0 = static_cast<std::size_t>(start * SR), n = static_cast<std::size_t>((dur + 0.3f) * SR);
        float ph = 0, br = 0;
        for (std::size_t i = 0; i < n; ++i) {
            const float t = static_cast<float>(i) / SR;
            float env = std::min(1.0f, t / 0.08f);
            if (t > dur) env *= std::max(0.0f, 1.0f - (t - dur) / 0.3f);
            ph += TAU * freq * (1.0f + 0.005f * std::sin(TAU * 5.2f * t) * std::min(1.0f, t * 2)) / SR;
            br += (r.bi() - br) * 0.3f;
            add(s0 + i, (std::sin(ph) + 0.12f * std::sin(ph * 2) + br * 0.05f) * vol * env);
        }
    }
    void bass(float start, float dur, float freq, float vol) {
        const std::size_t s0 = static_cast<std::size_t>(start * SR), n = static_cast<std::size_t>((dur + 0.2f) * SR);
        for (std::size_t i = 0; i < n; ++i) {
            const float t = static_cast<float>(i) / SR;
            float env = std::min(1.0f, t * 60.0f) * std::exp(-t * 1.2f);
            if (t > dur) env *= std::max(0.0f, 1.0f - (t - dur) / 0.2f);
            add(s0 + i, (std::sin(TAU * freq * t) + 0.25f * std::sin(TAU * freq * 2 * t)) * vol * env);
        }
    }

    // A small Schroeder reverb: four combs in parallel, then two all-passes.
    void reverb(float wet) {
        const int combLen[4] = {1557, 1617, 1491, 1422};
        const int apLen[2] = {556, 441};
        std::vector<float> acc(out.size(), 0.0f);
        for (int c = 0; c < 4; ++c) {
            std::vector<float> d(static_cast<std::size_t>(combLen[c]) * 2, 0.0f);
            std::size_t idx = 0;
            float lp = 0;
            for (std::size_t i = 0; i < out.size(); ++i) {
                const float y = d[idx];
                lp += (y - lp) * 0.45f;
                d[idx] = out[i] + lp * 0.84f;
                idx = (idx + 1) % d.size();
                acc[i] += y * 0.25f;
            }
        }
        for (int a = 0; a < 2; ++a) {
            std::vector<float> d(static_cast<std::size_t>(apLen[a]), 0.0f);
            std::size_t idx = 0;
            for (float& v : acc) {
                const float bufv = d[idx];
                const float y = -v + bufv;
                d[idx] = v + bufv * 0.5f;
                idx = (idx + 1) % d.size();
                v = y;
            }
        }
        for (std::size_t i = 0; i < out.size(); ++i) out[i] = out[i] * (1 - wet * 0.5f) + acc[i] * wet;
    }
};

float midiHz(float note) { return 440.0f * std::pow(2.0f, (note - 69.0f) / 12.0f); }

struct PieceStyle {
    int root;               // MIDI note of the key's root
    int scale[7];           // semitone steps of the mode
    int progression[4];     // scale degrees (0-based) of the chords, one per bar
    float bpm;
    int bars;
    int lead;               // 0 = bell, 1 = flute, 2 = pluck
    bool arpeggio, bassLine;
    std::uint32_t seed;
};

std::shared_ptr<SoundBuffer> compose(const PieceStyle& st) {
    const float beat = 60.0f / st.bpm, bar = beat * 4;
    Composer c(st.bars * bar + 5.0f);
    Rng r(st.seed);
    auto degreeNote = [&](int degree, int octave) {
        const int d = ((degree % 7) + 7) % 7, o = (degree - d) / 7;
        return st.root + st.scale[d] + 12 * (octave + o);
    };
    // A two-bar motif of (beat offset, scale-degree step, length in beats), reused with variations.
    struct Step { float at; int deg; float len; };
    std::vector<Step> motif;
    {
        float t = 0;
        int deg = 4;
        while (t < 8.0f) {
            const float lens[4] = {0.5f, 1.0f, 1.0f, 1.5f};
            float len = lens[r.range(4)];
            if (t + len > 8.0f) len = 8.0f - t;
            motif.push_back({t, deg, len});
            deg += r.range(5) - 2;
            deg = std::clamp(deg, 0, 9);
            t += len + (r.next() < 0.18f ? 0.5f : 0.0f);
        }
    }
    for (int b = 0; b < st.bars; ++b) {
        const float t0 = b * bar + 0.5f;
        const int chord = st.progression[b % 4];
        const bool intro = b < 2, outro = b >= st.bars - 2;
        // Harmony.
        for (int k = 0; k < 3; ++k) c.pad(t0, bar * 0.98f, midiHz(static_cast<float>(degreeNote(chord + k * 2, -1))), 0.06f);
        if (st.bassLine && !intro) {
            c.bass(t0, beat * 1.8f, midiHz(static_cast<float>(degreeNote(chord, -2))), 0.22f);
            c.bass(t0 + beat * 2, beat * 1.8f, midiHz(static_cast<float>(degreeNote(chord + (b % 2 ? 4 : 0), -2))), 0.16f);
        }
        if (st.arpeggio && !outro) {
            const int pattern[8] = {0, 2, 4, 7, 4, 2, 4, 2};
            for (int i = 0; i < 8; ++i) {
                if (r.next() < 0.12f) continue;
                c.pluck(t0 + i * beat * 0.5f, midiHz(static_cast<float>(degreeNote(chord + pattern[i], 0))), 0.16f, st.seed + b * 8 + i);
            }
        }
        // Melody: the motif, transposed onto the chord, rested every fourth bar pair.
        if (intro || outro || (b / 2) % 4 == 3) continue;
        const bool second = b % 2 == 1;
        for (const Step& s : motif) {
            if ((s.at >= 4.0f) != second) continue;
            const float at = t0 + (s.at - (second ? 4.0f : 0.0f)) * beat;
            int deg = s.deg + (chord % 3) - 1;
            if ((b / 2) % 2 == 1 && r.next() < 0.35f) deg += r.range(3) - 1; // variation
            const float hz = midiHz(static_cast<float>(degreeNote(deg, 1)));
            switch (st.lead) {
            case 0: c.bell(at, hz, 0.22f); break;
            case 1: c.flute(at, s.len * beat * 0.92f, hz, 0.16f, st.seed + b * 31); break;
            default: c.pluck(at, hz, 0.3f, st.seed + b * 31 + static_cast<int>(s.at * 4)); break;
            }
        }
    }
    c.reverb(0.42f);
    float a1 = 0, a2 = 0;
    for (float& v : c.out) { // keep it soft: roll off the top end
        a1 += (v - a1) * 0.42f;
        a2 += (a1 - a2) * 0.42f;
        v = a2;
    }
    auto buf = std::make_shared<SoundBuffer>();
    buf->samples = std::move(c.out);
    normalize(*buf, 0.7f);
    return buf;
}

const char* kPieceNames[] = {"MORNING IN THE MEADOW", "LANTERNLIGHT", "UNDER THE WHISPERWOOD"};

} // namespace

SoundBank::SoundBank() {
    sfx_.resize(static_cast<std::size_t>(Sfx::Count));
    auto& s = sfx_;
    auto at = [&](Sfx id) -> std::shared_ptr<SoundBuffer>& { return s[static_cast<std::size_t>(id)]; };
    at(Sfx::DigSoil) = noiseHit(0.22f, 18, 0.18f, 0.2f, 1, 0.5f, 90);
    at(Sfx::DigStone) = noiseHit(0.16f, 30, 0.45f, 0.8f, 2, 0.4f, 420);
    at(Sfx::DigWood) = noiseHit(0.2f, 22, 0.35f, 0.5f, 3, 0.9f, 190);
    at(Sfx::DigPlant) = noiseHit(0.18f, 20, 0.5f, 0.9f, 4);
    at(Sfx::DigGlass) = mixOf({noiseHit(0.12f, 35, 0.9f, 0.95f, 5), sweep(0.4f, 2400, 2350, 9, 0), sweep(0.35f, 3150, 3100, 11, 0)}, {0, 0.01f, 0.03f});
    at(Sfx::StepSoil) = noiseHit(0.09f, 40, 0.15f, 0.3f, 6);
    at(Sfx::StepStone) = noiseHit(0.07f, 55, 0.4f, 0.7f, 7);
    at(Sfx::StepWood) = noiseHit(0.09f, 40, 0.3f, 0.5f, 8, 0.6f, 230);
    at(Sfx::StepPlant) = noiseHit(0.1f, 35, 0.45f, 0.85f, 9);
    at(Sfx::Place) = noiseHit(0.14f, 28, 0.25f, 0.3f, 10, 1.0f, 140);
    at(Sfx::Pickup) = mixOf({sweep(0.07f, 880, 1100, 20, 0.1f), sweep(0.1f, 1320, 1500, 18, 0.1f)}, {0, 0.05f});
    at(Sfx::Hurt) = mixOf({sweep(0.25f, 420, 180, 8, 0.35f), noiseHit(0.12f, 30, 0.4f, 0.5f, 11)}, {0, 0});
    at(Sfx::Eat) = mixOf({noiseHit(0.08f, 45, 0.5f, 0.6f, 12), noiseHit(0.08f, 45, 0.5f, 0.6f, 13), noiseHit(0.08f, 45, 0.5f, 0.6f, 14)}, {0, 0.16f, 0.32f});
    at(Sfx::DoorOpen) = mixOf({sweep(0.3f, 210, 330, 6, 0.6f, 1.0f), noiseHit(0.1f, 30, 0.3f, 0.4f, 15, 0.8f, 160)}, {0, 0.22f});
    at(Sfx::DoorClose) = mixOf({sweep(0.18f, 300, 220, 10, 0.6f, 1.0f), noiseHit(0.14f, 26, 0.3f, 0.4f, 16, 1.0f, 120)}, {0, 0.12f});
    at(Sfx::Splash) = noiseHit(0.5f, 7, 0.35f, 0.6f, 17);
    at(Sfx::Click) = noiseHit(0.03f, 120, 0.9f, 0.9f, 18, 0.6f, 1800);
    at(Sfx::Craft) = mixOf({sweep(0.25f, 660, 660, 10, 0), sweep(0.35f, 990, 990, 8, 0), noiseHit(0.08f, 40, 0.4f, 0.5f, 19, 0.6f, 200)}, {0.05f, 0.14f, 0});
    at(Sfx::Boar) = grunt();
    at(Sfx::Hen) = cluck();
    at(Sfx::Woolhorn) = bleat();
    at(Sfx::Hit) = noiseHit(0.12f, 32, 0.3f, 0.35f, 20, 1.0f, 110);
    at(Sfx::Faint) = mixOf({sweep(0.5f, 520, 260, 4, 0.2f), sweep(0.7f, 390, 160, 3, 0.2f)}, {0, 0.35f});
    at(Sfx::Pop) = sweep(0.08f, 300, 900, 25, 0.0f);

    composer_ = std::thread([this] {
        const PieceStyle pieces[3] = {
            {62, {0, 2, 4, 5, 7, 9, 11}, {0, 5, 3, 4}, 88, 24, 0, true, true, 101},   // D major, bells over plucked arpeggios
            {57, {0, 2, 3, 5, 7, 9, 10}, {0, 3, 6, 4}, 64, 18, 1, false, false, 202}, // A dorian, slow flute over pads
            {65, {0, 2, 4, 6, 7, 9, 11}, {0, 1, 4, 3}, 76, 24, 2, true, true, 303},   // F lydian, plucked lead
        };
        std::vector<std::shared_ptr<SoundBuffer>> made;
        for (const auto& p : pieces) made.push_back(compose(p));
        music_ = std::move(made);
        musicReady_ = true;
    });
}

SoundBank::~SoundBank() {
    if (composer_.joinable()) composer_.join();
}

float SoundBank::rand01() {
    rng_ = rng_ * 1664525u + 1013904223u;
    return (rng_ >> 8) * (1.0f / 16777216.0f);
}

void SoundBank::setVolumes(float sfx, float music) {
    audio_.setGroupVolume(SfxGroup, sfx);
    audio_.setGroupVolume(MusicGroup, music);
    musicVolume_ = music;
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

void SoundBank::updateMusic(float dt, bool night) {
    if (!musicReady_ || musicVolume_ <= 0.001f) return;
    if (musicVoice_ && audio_.playing(musicVoice_)) return;
    if (musicVoice_) { // a piece just ended: leave a quiet stretch before the next
        musicVoice_ = 0;
        current_ = -1;
        musicGap_ = 45.0f + rand01() * 60.0f;
    }
    musicGap_ -= dt;
    if (musicGap_ > 0) return;
    int piece = night ? 1 : (rand01() < 0.5f ? 0 : 2);
    if (piece == lastPiece_ && !night) piece = piece == 0 ? 2 : 0;
    lastPiece_ = current_ = piece;
    musicVoice_ = audio_.play(music_[static_cast<std::size_t>(piece)], 1.0f, 1.0f, 0.0f, MusicGroup);
}

void SoundBank::stopMusic() {
    audio_.stopGroup(MusicGroup, 1.0f);
    musicVoice_ = 0;
    current_ = -1;
    musicGap_ = 4.0f;
}

int SoundBank::dumpWavs(const std::string& dir) {
    while (!musicReady_) std::this_thread::sleep_for(std::chrono::milliseconds(20));
    auto write = [&](const std::string& name, const SoundBuffer& b) {
        std::FILE* f = std::fopen((dir + "/" + name + ".wav").c_str(), "wb");
        if (!f) return false;
        const std::uint32_t n = static_cast<std::uint32_t>(b.samples.size()), bytes = n * 2, rate = static_cast<std::uint32_t>(b.sampleRate);
        const std::uint32_t riff = 36 + bytes, fmtLen = 16, byteRate = rate * 2;
        const std::uint16_t pcm = 1, ch = 1, align = 2, bits = 16;
        std::fwrite("RIFF", 1, 4, f); std::fwrite(&riff, 4, 1, f); std::fwrite("WAVEfmt ", 1, 8, f);
        std::fwrite(&fmtLen, 4, 1, f); std::fwrite(&pcm, 2, 1, f); std::fwrite(&ch, 2, 1, f); std::fwrite(&rate, 4, 1, f);
        std::fwrite(&byteRate, 4, 1, f); std::fwrite(&align, 2, 1, f); std::fwrite(&bits, 2, 1, f);
        std::fwrite("data", 1, 4, f); std::fwrite(&bytes, 4, 1, f);
        for (float v : b.samples) {
            const std::int16_t sv = static_cast<std::int16_t>(std::clamp(v, -1.0f, 1.0f) * 32767.0f);
            std::fwrite(&sv, 2, 1, f);
        }
        std::fclose(f);
        return true;
    };
    int count = 0;
    for (std::size_t i = 0; i < sfx_.size(); ++i) count += write("sfx" + std::to_string(i), *sfx_[i]) ? 1 : 0;
    for (std::size_t i = 0; i < music_.size(); ++i) count += write("music" + std::to_string(i), *music_[i]) ? 1 : 0;
    return count;
}

const char* SoundBank::nowPlaying() const { return current_ >= 0 ? kPieceNames[current_] : ""; }

} // namespace elf
