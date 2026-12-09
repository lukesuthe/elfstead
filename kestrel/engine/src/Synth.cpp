#include "kestrel/Synth.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace ke {

namespace {
constexpr float kPi = 3.14159265f;
constexpr float kInvRate = 1.0f / SynthRate;
constexpr int kControl = 16; // samples between pitch/filter updates

// sin(2*pi*p) for any p, accurate to about 0.1%.
inline float sin01(float p) {
    float x = p - std::floor(p + 0.5f); // [-0.5, 0.5)
    x *= 2.0f;
    const float y = 4.0f * x * (1.0f - std::fabs(x));
    return y * (0.775f + 0.225f * std::fabs(y));
}

// PolyBLEP: removes most of the aliasing from the jumps in saw and square waves.
inline float polyBlep(float t, float dt) {
    if (t < dt) {
        t /= dt;
        return t + t - t * t - 1.0f;
    }
    if (t > 1.0f - dt) {
        t = (t - 1.0f) / dt;
        return t * t + t + t + 1.0f;
    }
    return 0.0f;
}

inline float softClip(float x) {
    x = std::clamp(x, -3.0f, 3.0f);
    return x * (27.0f + x * x) / (27.0f + 9.0f * x * x);
}

// Per-sample multiplier that brings a level within 1% of its target in `seconds`.
inline float expCoef(float seconds) { return std::exp(-4.6f / (std::max(0.0005f, seconds) * SynthRate)); }
} // namespace

float midiToHz(float note) { return 440.0f * std::pow(2.0f, (note - 69.0f) / 12.0f); }

// ---------------------------------------------------------------------------------------------
// Filter
// ---------------------------------------------------------------------------------------------

void SvfFilter::coefficients(float cutoffHz, float resonance, float& g, float& k) {
    const float fc = std::clamp(cutoffHz, 20.0f, SynthRate * 0.45f);
    g = std::tan(kPi * fc * kInvRate);
    k = 2.0f - 1.96f * std::clamp(resonance, 0.0f, 1.0f);
}

float SvfFilter::process(float x, float g, float k, FilterMode mode) {
    const float a1 = 1.0f / (1.0f + g * (g + k)), a2 = g * a1, a3 = g * a2;
    const float v3 = x - ic2;
    const float v1 = a1 * ic1 + a2 * v3;
    const float v2 = ic2 + a2 * ic1 + a3 * v3;
    ic1 = 2.0f * v1 - ic1;
    ic2 = 2.0f * v2 - ic2;
    switch (mode) {
    case FilterMode::LowPass: return v2;
    case FilterMode::BandPass: return v1 * k;
    case FilterMode::HighPass: return x - k * v1 - v2;
    default: return x;
    }
}

// ---------------------------------------------------------------------------------------------
// Voice
// ---------------------------------------------------------------------------------------------

void SynthVoice::start(const Patch& patch, float hz, float velocity, float duration, float pan, std::uint32_t seed) {
    p_ = patch;
    hz_ = std::max(1.0f, hz);
    velocity_ = std::clamp(velocity, 0.0f, 1.0f);
    duration_ = duration;
    time_ = 0;
    rng_ = SynthRandom(seed);
    unison_ = std::clamp(p_.unison, 1, 4);
    for (int i = 0; i < 8; ++i) phase_[static_cast<std::size_t>(i)] = rng_.next();
    for (int u = 0; u < unison_; ++u) {
        const float spread = unison_ > 1 ? (static_cast<float>(u) / (unison_ - 1) * 2.0f - 1.0f) : 0.0f;
        const float cents = spread * p_.unisonCents * 0.5f;
        detune_[static_cast<std::size_t>(u)] = std::pow(2.0f, cents / 1200.0f);
        detune_[static_cast<std::size_t>(u + 4)] = std::pow(2.0f, (cents + p_.osc2Cents + p_.osc2Semis * 100.0f) / 1200.0f);
    }
    subPhase_ = 0;
    fmPhase_ = 0;
    filter_.reset();
    pan = std::clamp(pan, -1.0f, 1.0f);
    const float a = (pan + 1.0f) * 0.25f * kPi;
    panL_ = std::cos(a) * 1.4142f;
    panR_ = std::sin(a) * 1.4142f;

    attInc_ = 1.0f / (std::max(0.0005f, p_.amp.attack) * SynthRate);
    decCoef_ = expCoef(p_.amp.decay);
    relCoef_ = expCoef(p_.amp.release);
    fattInc_ = 1.0f / (std::max(0.0005f, p_.filterAdsr.attack) * SynthRate);
    fdecCoef_ = expCoef(p_.filterAdsr.decay);
    frelCoef_ = expCoef(p_.filterAdsr.release);
    level_ = 0;
    flevel_ = 0;
    stage_ = Stage::Attack;
    fstage_ = Stage::Attack;
    control_ = 0;

    if (p_.pluck > 0) {
        // Fill the string with a burst of noise; brighter plucks get less smoothing.
        stringLen_ = std::max(2.0f, SynthRate / hz_);
        const std::size_t n = static_cast<std::size_t>(stringLen_) + 2;
        string_.assign(n, 0.0f);
        const float smooth = 0.15f + 0.8f * std::clamp(p_.pluck, 0.0f, 1.0f);
        float lp = 0;
        for (float& v : string_) v = lp += (rng_.bi() - lp) * smooth;
        float mean = 0;
        for (float v : string_) mean += v;
        mean /= static_cast<float>(n);
        for (float& v : string_) v -= mean; // no DC thump
        stringPos_ = 0;
        stringPrev_ = 0;
    }
    updateControl();
}

void SynthVoice::release() {
    if (stage_ == Stage::Idle || stage_ == Stage::Kill) return;
    stage_ = Stage::Release;
    fstage_ = Stage::Release;
}

void SynthVoice::kill() {
    if (stage_ == Stage::Idle) return;
    stage_ = Stage::Kill;
}

void SynthVoice::updateControl() {
    // Pitch: base note, onset pitch envelope, glide across the note and delayed vibrato.
    float semis = p_.pitchEnv * std::exp(-time_ * p_.pitchDecay);
    if (p_.glide != 0.0f) semis += p_.glide * (duration_ > 0 ? std::min(1.0f, time_ / duration_) : std::min(1.0f, time_));
    if (p_.vibratoDepth > 0 && time_ > p_.vibratoDelay) {
        const float ramp = std::min(1.0f, (time_ - p_.vibratoDelay) * 3.0f);
        semis += p_.vibratoDepth * ramp * sin01(time_ * p_.vibratoRate);
    }
    const float hz = hz_ * std::exp2(semis / 12.0f);
    dphase_ = hz * kInvRate;
    // Filter: cutoff follows the key and opens with its envelope.
    if (p_.filter != FilterMode::Off) {
        const float follow = std::pow(hz / 261.6f, p_.keyTrack);
        const float cutoff = p_.cutoff * follow * std::exp2(p_.filterEnv * flevel_);
        SvfFilter::coefficients(cutoff, p_.resonance, g_, k_);
    }
    fmIndex_ = p_.fmIndex * (p_.fmDecay > 0 ? std::exp(-time_ * p_.fmDecay) : 1.0f);
}

float SynthVoice::osc(Wave w, float phase, float dphase) {
    switch (w) {
    case Wave::Sine: return sin01(phase);
    case Wave::Triangle: return 1.0f - 4.0f * std::fabs(phase - 0.5f);
    case Wave::Saw: return 2.0f * phase - 1.0f - polyBlep(phase, dphase);
    case Wave::Square: {
        const float pw = p_.pulseWidth;
        float v = phase < pw ? 1.0f : -1.0f;
        v += polyBlep(phase, dphase);
        float t2 = phase + (1.0f - pw);
        t2 -= std::floor(t2);
        v -= polyBlep(t2, dphase);
        return v * 0.8f;
    }
    case Wave::Noise: return rng_.bi();
    }
    return 0.0f;
}

void SynthVoice::render(float* l, float* r, int frames) {
    if (stage_ == Stage::Idle) return;
    const float killCoef = 0.99f;
    const float out1 = 1.0f - p_.osc2Mix, out2 = p_.osc2Mix;
    const float unisonNorm = 1.0f / std::sqrt(static_cast<float>(unison_));
    const float gain = p_.gain * velocity_;
    for (int i = 0; i < frames; ++i) {
        if (control_-- <= 0) {
            control_ = kControl;
            updateControl();
        }
        // Amplitude envelope.
        switch (stage_) {
        case Stage::Attack:
            level_ += attInc_;
            if (level_ >= 1.0f) {
                level_ = 1.0f;
                stage_ = Stage::Decay;
            }
            break;
        case Stage::Decay:
            level_ = p_.amp.sustain + (level_ - p_.amp.sustain) * decCoef_;
            if (p_.amp.sustain < 0.0005f && level_ < 0.0002f) stage_ = Stage::Idle;
            break;
        case Stage::Sustain: break;
        case Stage::Release:
            level_ *= relCoef_;
            if (level_ < 0.0002f) stage_ = Stage::Idle;
            break;
        case Stage::Kill:
            level_ *= killCoef;
            if (level_ < 0.0002f) stage_ = Stage::Idle;
            break;
        default: break;
        }
        if (stage_ == Stage::Idle) {
            level_ = 0;
            return;
        }
        // Filter envelope.
        switch (fstage_) {
        case Stage::Attack:
            flevel_ += fattInc_;
            if (flevel_ >= 1.0f) {
                flevel_ = 1.0f;
                fstage_ = Stage::Decay;
            }
            break;
        case Stage::Decay: flevel_ = p_.filterAdsr.sustain + (flevel_ - p_.filterAdsr.sustain) * fdecCoef_; break;
        case Stage::Release: flevel_ *= frelCoef_; break;
        default: break;
        }

        float s = 0.0f;
        if (p_.pluck > 0) {
            // Karplus-Strong: read the delay line, average with the last sample, write back damped.
            const std::size_t n = string_.size() - 2;
            const std::size_t i0 = static_cast<std::size_t>(stringPos_);
            const float cur = string_[i0];
            const float damp = 0.5f - 0.3f * p_.pluck;
            const float next = p_.pluckSustain * ((1.0f - damp) * cur + damp * stringPrev_);
            stringPrev_ = cur;
            string_[i0] = next;
            stringPos_ += 1.0f;
            if (stringPos_ >= static_cast<float>(n)) stringPos_ = 0;
            s = cur * 1.6f;
        } else {
            float pm = 0.0f;
            if (fmIndex_ > 0.0f) {
                fmPhase_ += dphase_ * p_.fmRatio;
                fmPhase_ -= std::floor(fmPhase_);
                pm = fmIndex_ * sin01(fmPhase_) * (1.0f / (2.0f * kPi));
            }
            for (int u = 0; u < unison_; ++u) {
                const std::size_t a = static_cast<std::size_t>(u), b = static_cast<std::size_t>(u + 4);
                const float d1 = dphase_ * detune_[a];
                float p1 = phase_[a] + pm;
                p1 -= std::floor(p1);
                if (out1 > 0) s += out1 * osc(p_.wave1, p1, d1);
                phase_[a] += d1;
                phase_[a] -= std::floor(phase_[a]);
                if (out2 > 0) {
                    const float d2 = dphase_ * detune_[b];
                    float p2 = phase_[b] + pm;
                    p2 -= std::floor(p2);
                    s += out2 * osc(p_.wave2, p2, d2);
                    phase_[b] += d2;
                    phase_[b] -= std::floor(phase_[b]);
                }
            }
            s *= unisonNorm;
            if (p_.sub > 0) {
                subPhase_ += dphase_ * 0.5f;
                subPhase_ -= std::floor(subPhase_);
                s += p_.sub * sin01(subPhase_);
            }
        }
        if (p_.noise > 0) s += p_.noise * rng_.bi();
        if (p_.filter != FilterMode::Off) s = filter_.process(s, g_, k_, p_.filter);
        if (p_.drive > 0) s = softClip(s * (1.0f + p_.drive * 4.0f)) / (1.0f + p_.drive);
        float v = s * level_ * gain;
        if (p_.tremoloDepth > 0) v *= 1.0f - p_.tremoloDepth * (0.5f + 0.5f * sin01(time_ * p_.tremoloRate));
        l[i] += v * panL_;
        r[i] += v * panR_;

        time_ += kInvRate;
        if (duration_ >= 0 && time_ >= duration_ && stage_ != Stage::Release && stage_ != Stage::Kill) release();
    }
}

// ---------------------------------------------------------------------------------------------
// Effects
// ---------------------------------------------------------------------------------------------

Reverb::Reverb() {
    const int combs[8] = {1116, 1188, 1277, 1356, 1422, 1491, 1557, 1617};
    const int aps[4] = {556, 441, 341, 225};
    const int spread = 23;
    for (int i = 0; i < 8; ++i) {
        combL_[static_cast<std::size_t>(i)].buf.assign(static_cast<std::size_t>(combs[i]), 0.0f);
        combR_[static_cast<std::size_t>(i)].buf.assign(static_cast<std::size_t>(combs[i] + spread), 0.0f);
    }
    for (int i = 0; i < 4; ++i) {
        apL_[static_cast<std::size_t>(i)].buf.assign(static_cast<std::size_t>(aps[i]), 0.0f);
        apR_[static_cast<std::size_t>(i)].buf.assign(static_cast<std::size_t>(aps[i] + spread), 0.0f);
    }
    setRoom(0.75f, 0.5f);
}

void Reverb::setRoom(float size, float damping) {
    feedback_ = 0.7f + 0.28f * std::clamp(size, 0.0f, 1.0f);
    damp_ = 0.4f * std::clamp(damping, 0.0f, 1.0f);
}

void Reverb::process(const float* inL, const float* inR, float* outL, float* outR, int frames) {
    auto combStep = [this](Comb& c, float in) {
        float& slot = c.buf[c.i];
        const float y = slot;
        c.store = y * (1.0f - damp_) + c.store * damp_;
        slot = in + c.store * feedback_;
        if (++c.i >= c.buf.size()) c.i = 0;
        return y;
    };
    auto apStep = [](AllPass& a, float in) {
        float& slot = a.buf[a.i];
        const float b = slot;
        slot = in + b * 0.5f;
        if (++a.i >= a.buf.size()) a.i = 0;
        return b - in;
    };
    for (int n = 0; n < frames; ++n) {
        const float in = (inL[n] + inR[n]) * 0.015f;
        float l = 0, r = 0;
        for (std::size_t c = 0; c < 8; ++c) {
            l += combStep(combL_[c], in);
            r += combStep(combR_[c], in);
        }
        for (std::size_t a = 0; a < 4; ++a) {
            l = apStep(apL_[a], l);
            r = apStep(apR_[a], r);
        }
        outL[n] += l * 3.0f;
        outR[n] += r * 3.0f;
    }
}

PingPongDelay::PingPongDelay() {
    l_.assign(static_cast<std::size_t>(SynthRate * 2), 0.0f);
    r_.assign(l_.size(), 0.0f);
    set(0.375f, 0.35f);
}

void PingPongDelay::set(float seconds, float feedback, float tone) {
    len_ = static_cast<std::size_t>(std::clamp(seconds, 0.01f, 1.95f) * SynthRate);
    feedback_ = std::clamp(feedback, 0.0f, 0.9f);
    tone_ = std::clamp(tone, 0.05f, 1.0f);
}

void PingPongDelay::process(const float* inL, const float* inR, float* outL, float* outR, int frames) {
    const std::size_t size = l_.size();
    for (int n = 0; n < frames; ++n) {
        const std::size_t rd = (pos_ + size - len_) % size;
        const float yl = l_[rd], yr = r_[rd];
        lpL_ += (yl - lpL_) * tone_;
        lpR_ += (yr - lpR_) * tone_;
        l_[pos_] = (inL[n] + inR[n]) * 0.5f + lpR_ * feedback_;
        r_[pos_] = lpL_ * feedback_;
        pos_ = (pos_ + 1) % size;
        outL[n] += yl;
        outR[n] += yr;
    }
}

void Compressor::set(float thresholdDb, float ratio, float attackMs, float releaseMs, float makeupDb) {
    threshold_ = std::pow(10.0f, thresholdDb / 20.0f);
    ratio_ = std::max(1.0f, ratio);
    attack_ = 1.0f - std::exp(-1.0f / (std::max(0.1f, attackMs) * 0.001f * SynthRate));
    release_ = 1.0f - std::exp(-1.0f / (std::max(1.0f, releaseMs) * 0.001f * SynthRate));
    makeup_ = std::pow(10.0f, makeupDb / 20.0f);
}

void Compressor::process(float* l, float* r, int frames) {
    for (int n = 0; n < frames; ++n) {
        const float peak = std::max(std::fabs(l[n]), std::fabs(r[n]));
        env_ += (peak - env_) * (peak > env_ ? attack_ : release_);
        float g = 1.0f;
        if (env_ > threshold_) g = (threshold_ + (env_ - threshold_) / ratio_) / env_;
        g *= makeup_;
        l[n] = softClip(l[n] * g);
        r[n] = softClip(r[n] * g);
    }
}

// ---------------------------------------------------------------------------------------------
// Rack
// ---------------------------------------------------------------------------------------------

SynthRack::SynthRack() {
    events_.reserve(512);
    comp_.set(-10.0f, 3.0f, 10.0f, 200.0f, 1.0f);
}

void SynthRack::note(int track, float midi, float velocity, float durationSeconds, std::uint64_t atSample, float pan) {
    noteHz(track, midiToHz(midi), velocity, durationSeconds, atSample, pan);
}

void SynthRack::noteHz(int track, float hz, float velocity, float durationSeconds, std::uint64_t atSample, float pan) {
    if (track < 0 || track >= MaxTracks || velocity <= 0.0f) return;
    const Event e{atSample, track, hz, velocity, durationSeconds, pan};
    auto it = std::upper_bound(events_.begin(), events_.end(), e, [](const Event& a, const Event& b) { return a.at < b.at; });
    events_.insert(it, e);
}

void SynthRack::releaseAll() {
    events_.clear();
    for (SynthVoice& v : voices_) v.release();
}

int SynthRack::activeVoices() const {
    int n = 0;
    for (const SynthVoice& v : voices_) n += v.active() ? 1 : 0;
    return n;
}

void SynthRack::startEvent(const Event& e) {
    if (tracks_[static_cast<std::size_t>(e.track)].mute) return;
    // A free voice, else the quietest one that is already fading out, else the quietest overall.
    SynthVoice* pick = nullptr;
    for (SynthVoice& v : voices_)
        if (!v.active()) {
            pick = &v;
            break;
        }
    if (!pick) {
        float best = 1e9f;
        for (SynthVoice& v : voices_) {
            const float score = v.loudness() + (v.releasing() ? 0.0f : 10.0f);
            if (score < best) {
                best = score;
                pick = &v;
            }
        }
    }
    seed_ = seed_ * 1664525u + 1013904223u;
    pick->track = e.track;
    pick->age = ages_++;
    pick->start(tracks_[static_cast<std::size_t>(e.track)].patch, e.hz, e.velocity, e.duration, e.pan, seed_);
}

void SynthRack::renderSplit(float* l, float* r, int frames) {
    int done = 0;
    while (done < frames) {
        const int n = std::min(BlockFrames, frames - done);
        onBlock(clock_, n);
        // Start every note due in this block.
        std::size_t due = 0;
        while (due < events_.size() && events_[due].at < clock_ + static_cast<std::uint64_t>(n)) startEvent(events_[due++]);
        if (due) events_.erase(events_.begin(), events_.begin() + static_cast<std::ptrdiff_t>(due));

        std::fill_n(dryL_.begin(), n, 0.0f);
        std::fill_n(dryR_.begin(), n, 0.0f);
        std::fill_n(revL_.begin(), n, 0.0f);
        std::fill_n(revR_.begin(), n, 0.0f);
        std::fill_n(delL_.begin(), n, 0.0f);
        std::fill_n(delR_.begin(), n, 0.0f);
        for (SynthVoice& v : voices_) {
            if (!v.active()) continue;
            std::fill_n(vl_.begin(), n, 0.0f);
            std::fill_n(vr_.begin(), n, 0.0f);
            v.render(vl_.data(), vr_.data(), n);
            const Track& t = tracks_[static_cast<std::size_t>(v.track)];
            const float a = (std::clamp(t.pan, -1.0f, 1.0f) + 1.0f) * 0.25f * kPi;
            const float gl = std::cos(a) * 1.4142f * t.volume, gr = std::sin(a) * 1.4142f * t.volume;
            for (int i = 0; i < n; ++i) {
                const float sl = vl_[static_cast<std::size_t>(i)] * gl, sr = vr_[static_cast<std::size_t>(i)] * gr;
                dryL_[static_cast<std::size_t>(i)] += sl;
                dryR_[static_cast<std::size_t>(i)] += sr;
                revL_[static_cast<std::size_t>(i)] += sl * t.reverb;
                revR_[static_cast<std::size_t>(i)] += sr * t.reverb;
                delL_[static_cast<std::size_t>(i)] += sl * t.delay;
                delR_[static_cast<std::size_t>(i)] += sr * t.delay;
            }
        }
        std::copy_n(dryL_.begin(), n, outL_.begin());
        std::copy_n(dryR_.begin(), n, outR_.begin());
        // Echoes also go into the room, so they sit in the same space.
        std::fill_n(vl_.begin(), n, 0.0f);
        std::fill_n(vr_.begin(), n, 0.0f);
        delay_.process(delL_.data(), delR_.data(), vl_.data(), vr_.data(), n);
        for (int i = 0; i < n; ++i) {
            const std::size_t k = static_cast<std::size_t>(i);
            outL_[k] += vl_[k];
            outR_[k] += vr_[k];
            revL_[k] += vl_[k] * 0.3f;
            revR_[k] += vr_[k] * 0.3f;
        }
        reverb_.process(revL_.data(), revR_.data(), outL_.data(), outR_.data(), n);
        for (int i = 0; i < n; ++i) {
            outL_[static_cast<std::size_t>(i)] *= masterGain;
            outR_[static_cast<std::size_t>(i)] *= masterGain;
        }
        comp_.process(outL_.data(), outR_.data(), n);
        std::copy_n(outL_.begin(), n, l + done);
        std::copy_n(outR_.begin(), n, r + done);
        clock_ += static_cast<std::uint64_t>(n);
        done += n;
    }
}

void SynthRack::render(float* out, int frames) {
    float l[BlockFrames], r[BlockFrames];
    int done = 0;
    while (done < frames) {
        const int n = std::min(BlockFrames, frames - done);
        renderSplit(l, r, n);
        for (int i = 0; i < n; ++i) {
            out[(done + i) * 2] += l[i];
            out[(done + i) * 2 + 1] += r[i];
        }
        done += n;
    }
}

// ---------------------------------------------------------------------------------------------
// Offline sound effects and WAV files
// ---------------------------------------------------------------------------------------------

std::shared_ptr<SoundBuffer> renderSound(const std::vector<SoundLayer>& layers, float room, float peak) {
    SynthRack rack;
    rack.compressor().set(0.0f, 1.0f, 1.0f, 50.0f, 0.0f); // effectively off: we normalise instead
    rack.masterGain = 1.0f;
    rack.reverb().setRoom(0.35f + room * 0.4f, 0.6f);
    float end = 0.0f;
    const int tracks = std::min(static_cast<int>(layers.size()), SynthRack::MaxTracks);
    for (int i = 0; i < tracks; ++i) {
        const SoundLayer& L = layers[static_cast<std::size_t>(i)];
        SynthRack::Track& t = rack.track(i);
        t.patch = L.patch;
        t.volume = 1.0f;
        t.reverb = room;
        t.delay = 0.0f;
        rack.noteHz(i, L.hz, L.velocity, L.duration, static_cast<std::uint64_t>(L.start * SynthRate));
        end = std::max(end, L.start + L.duration + L.patch.amp.release * 1.2f);
    }
    end += room * 0.6f + 0.02f;
    const int frames = static_cast<int>(end * SynthRate);
    std::vector<float> l(static_cast<std::size_t>(frames)), r(static_cast<std::size_t>(frames));
    rack.renderSplit(l.data(), r.data(), frames);

    auto buf = std::make_shared<SoundBuffer>();
    buf->sampleRate = SynthRate;
    buf->samples.resize(static_cast<std::size_t>(frames));
    float m = 1e-6f;
    for (std::size_t i = 0; i < buf->samples.size(); ++i) {
        buf->samples[i] = (l[i] + r[i]) * 0.5f;
        m = std::max(m, std::fabs(buf->samples[i]));
    }
    // Trim the silent tail, normalise and fade the ends so nothing clicks.
    std::size_t last = buf->samples.size();
    while (last > 64 && std::fabs(buf->samples[last - 1]) < m * 0.001f) --last;
    buf->samples.resize(last);
    const std::size_t n = buf->samples.size(), f = std::min<std::size_t>(n / 4, 48), tail = std::min<std::size_t>(n / 3, 600);
    for (float& v : buf->samples) v *= peak / m;
    for (std::size_t i = 0; i < f; ++i) buf->samples[i] *= static_cast<float>(i) / static_cast<float>(f);
    for (std::size_t i = 0; i < tail; ++i) buf->samples[n - 1 - i] *= static_cast<float>(i) / static_cast<float>(tail);
    return buf;
}

namespace {
bool writeWavData(const char* path, const float* data, std::size_t count, int channels, int rate) {
    std::FILE* f = std::fopen(path, "wb");
    if (!f) return false;
    const std::uint32_t bytes = static_cast<std::uint32_t>(count * 2), riff = 36 + bytes, fmtLen = 16;
    const std::uint32_t sr = static_cast<std::uint32_t>(rate), byteRate = sr * 2 * static_cast<std::uint32_t>(channels);
    const std::uint16_t pcm = 1, ch = static_cast<std::uint16_t>(channels), align = static_cast<std::uint16_t>(2 * channels), bits = 16;
    std::fwrite("RIFF", 1, 4, f);
    std::fwrite(&riff, 4, 1, f);
    std::fwrite("WAVEfmt ", 1, 8, f);
    std::fwrite(&fmtLen, 4, 1, f);
    std::fwrite(&pcm, 2, 1, f);
    std::fwrite(&ch, 2, 1, f);
    std::fwrite(&sr, 4, 1, f);
    std::fwrite(&byteRate, 4, 1, f);
    std::fwrite(&align, 2, 1, f);
    std::fwrite(&bits, 2, 1, f);
    std::fwrite("data", 1, 4, f);
    std::fwrite(&bytes, 4, 1, f);
    std::vector<std::int16_t> pcm16(count);
    for (std::size_t i = 0; i < count; ++i) pcm16[i] = static_cast<std::int16_t>(std::clamp(data[i], -1.0f, 1.0f) * 32767.0f);
    std::fwrite(pcm16.data(), 2, count, f);
    std::fclose(f);
    return true;
}
} // namespace

bool writeWav(const char* path, const SoundBuffer& sound) {
    return writeWavData(path, sound.samples.data(), sound.samples.size(), 1, sound.sampleRate);
}

bool writeWavStereo(const char* path, const std::vector<float>& interleaved, int sampleRate) {
    return writeWavData(path, interleaved.data(), interleaved.size(), 2, sampleRate);
}

} // namespace ke
