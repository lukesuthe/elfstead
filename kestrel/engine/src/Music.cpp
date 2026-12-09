#include "kestrel/Music.h"

#include <algorithm>
#include <cmath>

namespace ke {

namespace {
constexpr float kTau = 6.2831853f;
int floorDiv(int a, int b) { return (a >= 0) ? a / b : -((-a + b - 1) / b); }
int floorMod(int a, int b) { return a - floorDiv(a, b) * b; }
std::uint32_t hash3(std::uint32_t a, std::uint32_t b, std::uint32_t c) {
    std::uint32_t h = a * 0x9E3779B1u ^ (b + 0x7F4A7C15u) * 0x85EBCA77u ^ (c + 0x165667B1u) * 0xC2B2AE3Du;
    h ^= h >> 15;
    h *= 0x2C1B3C6Du;
    h ^= h >> 12;
    return h;
}
float hash01(std::uint32_t a, std::uint32_t b, std::uint32_t c) { return static_cast<float>(hash3(a, b, c) >> 8) * (1.0f / 16777216.0f); }
} // namespace

// The rack calls back into the player at every block so it can compose just ahead of the music.
class MusicPlayer::Rack : public SynthRack {
public:
    explicit Rack(MusicPlayer* p) : player(p) {}
    void onBlock(std::uint64_t start, int frames) override { player->compose(start, frames); }
    MusicPlayer* player;
};

MusicPlayer::MusicPlayer(std::vector<MusicStyle> styles, std::uint32_t seed)
    : styles_(std::move(styles)), rack_(std::make_unique<Rack>(this)), rng_(seed), seedRng_(seed * 7919u + 13u) {
    quietUntil_ = static_cast<std::uint64_t>(1.5f * SynthRate); // a moment of quiet before the first piece
}

MusicPlayer::~MusicPlayer() = default;

void MusicPlayer::setMood(int style) { mood_ = (style >= 0 && style < static_cast<int>(styles_.size())) ? style : -1; }
void MusicPlayer::setIntensity(float x) { intensity_ = std::clamp(x, 0.0f, 1.0f); }
void MusicPlayer::setGap(float minSeconds, float maxSeconds) {
    gapMin_ = std::max(0.0f, minSeconds);
    gapMax_ = std::max(gapMin_.load(), maxSeconds);
}
void MusicPlayer::playNow() { skipGap_ = true; }
void MusicPlayer::setFixedSeed(std::uint32_t s) { fixedSeed_ = s; }

const std::string& MusicPlayer::playingTitle() const {
    const int st = playingStyle_.load(), t = titleIndex_.load();
    if (st < 0 || t < 0 || st >= static_cast<int>(styles_.size())) return empty_;
    const auto& titles = styles_[static_cast<std::size_t>(st)].titles;
    return t < static_cast<int>(titles.size()) ? titles[static_cast<std::size_t>(t)] : empty_;
}

void MusicPlayer::render(float* out, int frames) { rack_->render(out, frames); }

std::vector<float> MusicPlayer::renderOffline(float seconds) {
    const int frames = static_cast<int>(seconds * SynthRate);
    std::vector<float> out(static_cast<std::size_t>(frames) * 2, 0.0f);
    rack_->render(out.data(), frames);
    return out;
}

int MusicPlayer::degreeToMidi(int degree, int octave) const {
    const MusicStyle& s = styles_[static_cast<std::size_t>(style_)];
    const int d = floorMod(degree, 7), o = floorDiv(degree, 7);
    return 12 * (octave + 1) + floorMod(s.root, 12) + s.mode[static_cast<std::size_t>(d)] + 12 * o;
}

int MusicPlayer::snapToChord(int degree, int chordRoot) const {
    const bool sev = styles_[static_cast<std::size_t>(style_)].sevenths;
    int best = degree, bestDist = 1000;
    for (int k = -3; k <= 3; ++k)
        for (int t : {0, 2, 4, 6}) {
            if (t == 6 && !sev) continue;
            const int c = chordRoot + t + 7 * k;
            const int dist = std::abs(c - degree) * 2 + (t == 6 ? 1 : 0); // ties go to the plainer chord tone
            if (dist < bestDist) {
                bestDist = dist;
                best = c;
            }
        }
    return best;
}

int MusicPlayer::chordAt(int bar) const {
    if (bar >= totalBars_ - 1) return 0; // every piece ends at home
    const Section& sec = form_[static_cast<std::size_t>(sectionOfBar_[static_cast<std::size_t>(bar)])];
    const auto& prog = progs_[static_cast<std::size_t>(sec.progression)];
    const int ib = barInSection_[static_cast<std::size_t>(bar)];
    if (sec.kind == Section::Outro && ib == sec.bars - 2) return 4; // a dominant just before the end
    return prog[static_cast<std::size_t>(ib) % prog.size()];
}

std::vector<MusicPlayer::MotifNote> MusicPlayer::makeMotif(SynthRandom& r, int startDegree, int bars, float density) const {
    const MusicStyle& s = styles_[static_cast<std::size_t>(style_)];
    std::vector<MotifNote> m;
    const float beats = static_cast<float>(bars * 4);
    float t = 0;
    int deg = startDegree, dir = r.chance(0.5f) ? 1 : -1;
    while (t < beats - 0.01f) {
        // Note lengths: busier styles lean on eighths, calmer ones on longer notes.
        const float w[5] = {0.4f + density * 3.0f, 3.0f, 1.2f, 0.6f + (1.0f - density) * 2.0f, 0.3f};
        const float lens[5] = {0.5f, 1.0f, 1.5f, 2.0f, 0.25f};
        float total = 0;
        for (float x : w) total += x;
        float pick = r.next() * total;
        float len = 1.0f;
        for (int i = 0; i < 5; ++i) {
            if (pick < w[i]) {
                len = lens[i];
                break;
            }
            pick -= w[i];
        }
        if (len == 0.25f) len = 0.5f; // sixteenths come in pairs: treat as two eighths below
        const float phraseEnd = std::floor(t / 4.0f) * 4.0f + 4.0f;
        if (t + len > phraseEnd) len = phraseEnd - t;
        if (t >= beats - 2.0f) len = beats - t; // the motif ends on a long note
        const bool rest = t > 0.0f && t < beats - 2.0f && r.chance(s.leadRest);
        m.push_back({t, len, deg, rest});
        // Contour: mostly steps that keep going one way, sometimes a repeat or a leap that then turns back.
        const float x = r.next();
        if (x < 0.55f) {
            if (r.chance(0.3f)) dir = -dir;
            deg += dir;
        } else if (x < 0.68f) {
            // repeat
        } else if (x < 0.9f) {
            deg += dir * 2;
        } else {
            deg += dir * (3 + r.range(2));
            dir = -dir;
        }
        if (deg > 9) {
            deg = 18 - deg;
            dir = -1;
        }
        if (deg < -2) {
            deg = -4 - deg;
            dir = 1;
        }
        t += len;
    }
    return m;
}

void MusicPlayer::startPiece(int style, std::uint64_t at) {
    style_ = style;
    const MusicStyle& s = styles_[static_cast<std::size_t>(style)];
    pieceSeed_ = fixedSeed_.load() ? fixedSeed_.load() : seedRng_.nextU();
    rng_ = SynthRandom(pieceSeed_);
    SynthRandom& r = rng_;

    const float bpm = s.bpmMin + (s.bpmMax - s.bpmMin) * r.next();
    samplesPerBeat_ = 60.0 * SynthRate / bpm;

    // Two progressions: the main one and a contrasting one for the B section.
    const auto& all = s.progressions;
    const int a = r.range(static_cast<int>(all.size()));
    int b = a;
    if (all.size() > 1)
        while (b == a) b = r.range(static_cast<int>(all.size()));
    progs_.clear();
    progs_.push_back(all[static_cast<std::size_t>(a)]);
    if (b != a) progs_.push_back(all[static_cast<std::size_t>(b)]);
    else { // only one: start it from its middle
        std::vector<int> rot = all[static_cast<std::size_t>(a)];
        std::rotate(rot.begin(), rot.begin() + static_cast<std::ptrdiff_t>(rot.size() / 2), rot.end());
        progs_.push_back(rot);
    }

    // Song form.
    form_.clear();
    form_.push_back({Section::Intro, r.chance(0.5f) ? 2 : 4, 0.25f, 0});
    form_.push_back({Section::A, 8, 0.55f, 0});
    form_.push_back({Section::B, 8, 0.8f, 1});
    if (r.chance(0.4f)) form_.push_back({Section::Breakdown, 4, 0.3f, 1});
    form_.push_back({Section::A, 8, 0.7f, 0});
    form_.push_back({Section::Outro, 4, 0.2f, 0});
    sectionOfBar_.clear();
    barInSection_.clear();
    for (std::size_t i = 0; i < form_.size(); ++i)
        for (int k = 0; k < form_[i].bars; ++k) {
            sectionOfBar_.push_back(static_cast<int>(i));
            barInSection_.push_back(k);
        }
    totalBars_ = static_cast<int>(sectionOfBar_.size());

    const float density = s.energy;
    motifA_ = makeMotif(r, 4 + (r.chance(0.5f) ? 0 : 2), 2, density);
    motifB_ = makeMotif(r, 2 + r.range(3), 2, std::min(1.0f, density + 0.15f));

    // Instruments and the room.
    for (int i = 0; i < MusicPartCount; ++i) {
        const MusicStyle::PartSetup& ps = s.parts[static_cast<std::size_t>(i)];
        SynthRack::Track& t = rack_->track(i);
        t.patch = ps.patch;
        t.volume = ps.volume;
        t.pan = ps.pan;
        t.reverb = ps.reverb;
        t.delay = ps.delay;
        t.mute = !ps.used;
    }
    rack_->reverb().setRoom(s.room, s.damping);
    rack_->delay().set(static_cast<float>(samplesPerBeat_ * s.delayBeats / SynthRate), s.delayFeedback, 0.3f);

    for (int i = 0; i < 4; ++i) lastVoicing_[static_cast<std::size_t>(i)] = degreeToMidi(i * 2, s.padOctave);
    lastLead_ = 4;
    lastCounter_ = 2;
    energySmooth_ = 0.3f;
    playing_ = true;
    ending_ = false;
    bar_ = 0;
    nextBarAt_ = at;
    titleIndex_ = s.titles.empty() ? -1 : r.range(static_cast<int>(s.titles.size()));
    playingStyle_ = style;
}

void MusicPlayer::endPieceSoon() {
    ending_ = true;
    const Section& cur = form_[static_cast<std::size_t>(sectionOfBar_[static_cast<std::size_t>(std::min(bar_, totalBars_ - 1))])];
    if (cur.kind == Section::Outro || bar_ >= totalBars_) return;
    // Replace the rest of the piece with a two-bar ending.
    sectionOfBar_.resize(static_cast<std::size_t>(bar_));
    barInSection_.resize(static_cast<std::size_t>(bar_));
    form_.push_back({Section::Outro, 2, 0.15f, 0});
    for (int k = 0; k < 2; ++k) {
        sectionOfBar_.push_back(static_cast<int>(form_.size() - 1));
        barInSection_.push_back(k);
    }
    totalBars_ = bar_ + 2;
}

void MusicPlayer::compose(std::uint64_t blockStart, int frames) {
    const int want = mood_.load();
    if (!playing_) {
        if (skipGap_.exchange(false)) quietUntil_ = blockStart;
        if (want >= 0 && blockStart >= quietUntil_) startPiece(want, blockStart + 256);
        return;
    }
    if (want != style_ && !ending_) endPieceSoon();
    const std::uint64_t lookahead = static_cast<std::uint64_t>(samplesPerBeat_);
    while (playing_ && nextBarAt_ < blockStart + static_cast<std::uint64_t>(frames) + lookahead) {
        if (bar_ >= totalBars_) {
            playing_ = false;
            playingStyle_ = -1;
            titleIndex_ = -1;
            // A mood change gets a short pause; otherwise leave a longer quiet stretch.
            const bool changed = ending_ && want >= 0 && want != style_;
            const float gap = changed ? 4.0f + rng_.next() * 6.0f : gapMin_.load() + (gapMax_.load() - gapMin_.load()) * seedRng_.next();
            quietUntil_ = nextBarAt_ + static_cast<std::uint64_t>((3.0f + gap) * SynthRate);
            break;
        }
        composeBar(nextBarAt_);
        ++bar_;
        nextBarAt_ += static_cast<std::uint64_t>(samplesPerBeat_ * 4.0);
    }
}

void MusicPlayer::composeBar(std::uint64_t barStart) {
    const MusicStyle& s = styles_[static_cast<std::size_t>(style_)];
    SynthRandom& r = rng_;
    const int b = bar_;
    const int si = sectionOfBar_[static_cast<std::size_t>(b)];
    const Section& sec = form_[static_cast<std::size_t>(si)];
    const int ib = barInSection_[static_cast<std::size_t>(b)];
    const bool lastBarOfSection = ib == sec.bars - 1;
    const bool finalBar = b == totalBars_ - 1;
    const int chord = chordAt(b);
    const int nextChord = b + 1 < totalBars_ ? chordAt(b + 1) : 0;

    const float target = std::clamp(sec.energy * (0.6f + 0.5f * s.energy) + intensity_.load() * 0.45f, 0.0f, 1.0f);
    energySmooth_ += (target - energySmooth_) * 0.6f;
    const float e = energySmooth_;
    const double spb = samplesPerBeat_;
    const float beatSec = static_cast<float>(spb / SynthRate);

    auto at = [&](float beat, float jitterSec) {
        // Swing: off-beat eighths land a little late.
        const float frac = beat - std::floor(beat);
        if (std::fabs(frac - 0.5f) < 0.01f) beat += s.swing * 0.5f;
        const double t = beat * spb + static_cast<double>(r.bi() * jitterSec * SynthRate);
        return barStart + static_cast<std::uint64_t>(std::max(0.0, t));
    };
    auto used = [&](MusicPart p) { return s.part(p).used; };
    auto play = [&](MusicPart p, float midi, float vel, float durBeats, std::uint64_t when, float pan = 0.0f) {
        rack_->note(static_cast<int>(p), midi, vel, durBeats * beatSec, when, pan);
    };
    const int chordTones = s.sevenths ? 4 : 3;

    // --- Pad: the chord, voiced close to the last one so the harmony glides ---
    if (used(MusicPart::Pad)) {
        std::array<int, 4> base{};
        for (int i = 0; i < chordTones; ++i) base[static_cast<std::size_t>(i)] = degreeToMidi(chord + i * 2, s.padOctave);
        std::array<int, 4> best = base;
        int bestCost = 1 << 30;
        const int centre = degreeToMidi(2, s.padOctave);
        for (int inv = 0; inv < chordTones; ++inv)
            for (int shift = -12; shift <= 12; shift += 12) {
                std::array<int, 4> v = base;
                for (int i = 0; i < inv; ++i) v[static_cast<std::size_t>(i)] += 12;
                for (int i = 0; i < chordTones; ++i) v[static_cast<std::size_t>(i)] += shift;
                std::sort(v.begin(), v.begin() + chordTones);
                int cost = 0;
                for (int i = 0; i < chordTones; ++i) cost += std::abs(v[static_cast<std::size_t>(i)] - lastVoicing_[static_cast<std::size_t>(i)]);
                cost += std::abs(v[0] - centre) / 2; // stay in the pad's register
                if (cost < bestCost) {
                    bestCost = cost;
                    best = v;
                }
            }
        lastVoicing_ = best;
        const float len = finalBar ? 7.0f : 3.95f;
        for (int i = 0; i < chordTones; ++i)
            play(MusicPart::Pad, static_cast<float>(best[static_cast<std::size_t>(i)]), 0.45f + 0.25f * e, len, at(0.0f, 0.004f),
                 (static_cast<float>(i) / std::max(1, chordTones - 1) - 0.5f) * 0.6f);
    }

    // --- Drone: a low tonic under everything, every other bar ---
    if (used(MusicPart::Drone) && ib % 2 == 0) {
        play(MusicPart::Drone, static_cast<float>(degreeToMidi(0, s.bassOctave + 1)), 0.5f, finalBar ? 8.0f : 7.9f, at(0.0f, 0.0f));
    }

    // --- Bass ---
    const bool bassOn = used(MusicPart::Bass) && (sec.kind != Section::Intro || e > 0.5f) && (sec.kind != Section::Breakdown || ib >= 2);
    if (bassOn) {
        const float root = static_cast<float>(degreeToMidi(chord, s.bassOctave));
        const float fifth = static_cast<float>(degreeToMidi(chord + 4, s.bassOctave));
        const float vel = 0.6f + 0.3f * e;
        BassShape shape = s.bass;
        if (e < 0.4f && (shape == BassShape::Walk || shape == BassShape::Pulse)) shape = BassShape::RootFifth;
        if (finalBar || sec.kind == Section::Outro) shape = BassShape::Held;
        switch (shape) {
        case BassShape::Held: play(MusicPart::Bass, root, vel, finalBar ? 6.0f : 3.8f, at(0, 0.002f)); break;
        case BassShape::RootFifth:
            play(MusicPart::Bass, root, vel, 1.8f, at(0, 0.002f));
            play(MusicPart::Bass, r.chance(0.7f) ? fifth : root + 12.0f, vel * 0.85f, 1.6f, at(2, 0.004f));
            if (e > 0.65f && r.chance(0.5f)) play(MusicPart::Bass, root, vel * 0.7f, 0.45f, at(3.5f, 0.004f));
            break;
        case BassShape::Pulse:
            for (int i = 0; i < 8; ++i) {
                const bool oct = (i == 3 || i == 7) && r.chance(0.5f);
                play(MusicPart::Bass, oct ? root + 12.0f : root, vel * (i % 2 == 0 ? 1.0f : 0.7f), 0.42f, at(i * 0.5f, 0.003f));
            }
            break;
        case BassShape::Walk: {
            const float third = static_cast<float>(degreeToMidi(chord + 2, s.bassOctave));
            const int nextRoot = degreeToMidi(nextChord, s.bassOctave);
            const int approach = degreeToMidi(nextChord + (r.chance(0.5f) ? 1 : -1), s.bassOctave);
            const float notes[4] = {root, r.chance(0.5f) ? third : fifth, r.chance(0.5f) ? fifth : third, static_cast<float>(approach != nextRoot ? approach : nextRoot + 2)};
            for (int i = 0; i < 4; ++i) play(MusicPart::Bass, notes[i], vel * (i == 0 ? 1.0f : 0.8f), 0.9f, at(static_cast<float>(i), 0.004f));
            break;
        }
        }
    }

    // --- Arpeggio ---
    const bool arpOn = used(MusicPart::Arp) && e > 0.3f && !finalBar && sec.kind != Section::Breakdown;
    if (arpOn) {
        int tones[4];
        for (int i = 0; i < 3; ++i) tones[i] = degreeToMidi(chord + i * 2, s.arpOctave);
        tones[3] = tones[0] + 12;
        float rate = s.arpRate;
        if (rate > 2.0f && e < 0.5f) rate = 2.0f;
        const int steps = static_cast<int>(4.0f * rate);
        static const int up[8] = {0, 1, 2, 3, 0, 1, 2, 3}, updown[8] = {0, 1, 2, 3, 2, 1, 0, 1}, broken[8] = {0, 2, 1, 2, 3, 2, 1, 2};
        for (int i = 0; i < steps; ++i) {
            if (r.chance(0.08f + (1.0f - e) * 0.2f)) continue;
            int idx = 0;
            switch (s.arp) {
            case ArpShape::Up: idx = up[i % 8]; break;
            case ArpShape::UpDown: idx = updown[i % 8]; break;
            case ArpShape::Broken: idx = broken[i % 8]; break;
            case ArpShape::Random: idx = r.range(4); break;
            }
            const float beat = static_cast<float>(i) / rate;
            const bool onBeat = std::fabs(beat - std::round(beat)) < 0.01f;
            play(MusicPart::Arp, static_cast<float>(tones[idx]), (0.4f + 0.3f * e) * (onBeat ? 1.0f : 0.75f), 0.9f / rate, at(beat, 0.003f));
        }
    }

    // --- Lead: the motif as call, repeat, variation and answer ---
    const bool leadSection = sec.kind == Section::A || sec.kind == Section::B || sec.kind == Section::Breakdown;
    if (used(MusicPart::Lead) && leadSection && !(sec.kind == Section::Breakdown && ib >= 2)) {
        const std::vector<MotifNote>& motif = sec.kind == Section::B ? motifB_ : motifA_;
        const int p = ib % 4;           // place in the four-bar phrase
        const int half = p % 2;         // which bar of the two-bar motif
        const bool secondPass = si >= 3; // A' (or later): lift the opening a third
        const int shift = (secondPass && p < 2 && sec.kind == Section::A) ? 2 : 0;
        const bool cadence = p == 3;
        const bool phraseEnd = cadence && (ib + 1) % 8 == 0;
        std::vector<const MotifNote*> notes;
        for (const MotifNote& n : motif)
            if (n.beat >= half * 4.0f && n.beat < half * 4.0f + 4.0f) notes.push_back(&n);
        for (std::size_t k = 0; k < notes.size(); ++k) {
            const MotifNote& n = *notes[k];
            if (n.rest) continue;
            const float beat = n.beat - half * 4.0f;
            int deg = n.degree + shift;
            const bool strong = std::fabs(beat - std::round(beat)) < 0.01f && static_cast<int>(std::round(beat)) % 2 == 0;
            if (p == 2 && !strong && r.chance(0.4f)) deg += r.chance(0.5f) ? 1 : -1; // variation
            const bool last = k + 1 == notes.size();
            if (cadence && last) deg = phraseEnd ? snapToChord(0, chord) : snapToChord(deg, chord);
            else if (strong) deg = snapToChord(deg, chord);
            int midi = degreeToMidi(deg, s.leadOctave);
            const int lo = degreeToMidi(-3, s.leadOctave), hi = degreeToMidi(11, s.leadOctave);
            while (midi > hi) midi -= 12;
            while (midi < lo) midi += 12;
            float len = n.len * 0.92f;
            if (cadence && last) len = std::max(len, 1.8f);
            // A little ornament: split a long note with a neighbouring tone now and then.
            if (n.len >= 1.5f && e > 0.5f && r.chance(0.25f) && !last) {
                play(MusicPart::Lead, static_cast<float>(midi), 0.5f + 0.3f * e, 0.45f, at(beat, 0.006f));
                play(MusicPart::Lead, static_cast<float>(degreeToMidi(deg + 1, s.leadOctave) + (midi - degreeToMidi(deg, s.leadOctave))), 0.42f + 0.25f * e, 0.4f,
                     at(beat + 0.5f, 0.006f));
                play(MusicPart::Lead, static_cast<float>(midi), 0.45f + 0.3f * e, len - 1.0f, at(beat + 1.0f, 0.006f));
            } else {
                play(MusicPart::Lead, static_cast<float>(midi), (0.5f + 0.3f * e) * (strong ? 1.0f : 0.85f), len, at(beat, 0.006f));
            }
            lastLead_ = deg;
        }
    }

    // --- Counter-melody: slow chord tones moving by step, under the lead ---
    if (used(MusicPart::Counter) && (sec.kind == Section::B || (sec.kind == Section::A && e > 0.62f))) {
        for (int h = 0; h < 2; ++h) {
            const int next = snapToChord(lastCounter_ + (r.chance(0.5f) ? 1 : -1), chord);
            lastCounter_ = std::clamp(next, -2, 7);
            play(MusicPart::Counter, static_cast<float>(degreeToMidi(lastCounter_, s.leadOctave - 1)), 0.4f + 0.2f * e, 1.9f, at(h * 2.0f, 0.006f), 0.3f);
        }
    }

    // --- Chimes: a few bright, soft notes in the quiet places ---
    if (used(MusicPart::Chime) && (sec.kind == Section::Intro || sec.kind == Section::Breakdown || sec.kind == Section::Outro || e < 0.5f) && r.chance(0.6f)) {
        const int count = 1 + r.range(3);
        for (int i = 0; i < count; ++i) {
            const float beat = static_cast<float>(r.range(8)) * 0.5f;
            const int deg = chord + 2 * r.range(3) + (r.chance(0.3f) ? 7 : 0);
            play(MusicPart::Chime, static_cast<float>(degreeToMidi(deg, s.leadOctave + 1)), 0.25f + 0.15f * r.next(), 0.5f, at(beat, 0.01f), r.bi() * 0.7f);
        }
    }

    // --- Percussion ---
    if (s.drums > 0.0f) {
        const bool groove = sec.kind == Section::A || sec.kind == Section::B;
        const bool kickOn = used(MusicPart::Kick) && groove && e > 0.55f - 0.2f * s.drums;
        const bool snareOn = used(MusicPart::Snare) && groove && e > 0.62f - 0.15f * s.drums;
        const bool hatOn = used(MusicPart::Hat) && (groove || (sec.kind == Section::Breakdown && ib >= 2)) && e > 0.45f - 0.2f * s.drums;
        const bool percOn = used(MusicPart::Perc) && sec.kind != Section::Outro && e > 0.35f - 0.2f * s.drums;
        const bool fill = lastBarOfSection && groove && e > 0.55f;
        for (int i = 0; i < 16; ++i) {
            const float beat = i * 0.25f;
            if (fill && i >= 12) {
                if (used(MusicPart::Snare)) play(MusicPart::Snare, s.part(MusicPart::Snare).note + (i - 12) * 1.0f, 0.35f + 0.12f * (i - 12), 0.1f, at(beat, 0.0f));
                continue;
            }
            if (kickOn) {
                float pk = 0.0f;
                if (i == 0) pk = 1.0f;
                else if (i == 8) pk = 0.9f;
                else if (i == 6 || i == 10 || i == 14) pk = (e - 0.5f) * 0.8f * s.drums;
                else if (i == 3 || i == 11) pk = (e - 0.7f) * 0.5f * s.drums;
                if (r.chance(pk)) play(MusicPart::Kick, s.part(MusicPart::Kick).note, i % 8 == 0 ? 0.9f : 0.7f, 0.2f, at(beat, 0.0f));
            }
            if (snareOn && (i == 4 || i == 12)) play(MusicPart::Snare, s.part(MusicPart::Snare).note, 0.65f + 0.2f * e, 0.12f, at(beat, 0.002f));
            if (snareOn && e > 0.8f && i == 15 && r.chance(0.3f)) play(MusicPart::Snare, s.part(MusicPart::Snare).note, 0.3f, 0.08f, at(beat, 0.002f));
            if (hatOn) {
                if (i % 2 == 0 && r.chance(0.92f)) play(MusicPart::Hat, s.part(MusicPart::Hat).note, i % 4 == 0 ? 0.5f : 0.33f, 0.05f, at(beat, 0.002f), 0.25f);
                else if (i % 2 == 1 && e > 0.75f && r.chance(0.45f)) play(MusicPart::Hat, s.part(MusicPart::Hat).note, 0.2f, 0.04f, at(beat, 0.002f), 0.25f);
            }
            if (percOn) {
                // The pattern is fixed for the whole section, so it reads as a groove rather than noise.
                const float pp = hash01(pieceSeed_, static_cast<std::uint32_t>(si), static_cast<std::uint32_t>(i));
                const float want = (i % 4 == 0 ? 0.55f : i % 2 == 0 ? 0.35f : 0.18f) * (0.5f + e);
                if (pp < want)
                    play(MusicPart::Perc, s.part(MusicPart::Perc).note + (pp < want * 0.4f ? 5.0f : 0.0f), 0.3f + 0.3f * e * (i % 4 == 0 ? 1.0f : 0.7f), 0.1f,
                         at(beat, 0.003f), -0.3f);
            }
        }
    }
}

// =================================================================================================
// Ambience
// =================================================================================================

namespace {
enum AmbTrack { TBirdUp, TBirdDown, TBirdTrill, TCricket, TDrip, TBubble };

Patch sinePatch(float attack, float decay, float release) {
    Patch p;
    p.wave1 = Wave::Sine;
    p.filter = FilterMode::Off;
    p.amp = {attack, decay, 0.0f, release};
    p.gain = 0.5f;
    return p;
}
} // namespace

Ambience::Ambience(std::uint32_t seed) : rng_(seed) {
    for (auto& t : target_) t = 0.0f;
    level_.fill(0.0f);
    Patch up = sinePatch(0.008f, 0.09f, 0.03f);
    up.amp.sustain = 0.6f;
    up.glide = 7.0f;
    up.fmRatio = 2.0f;
    up.fmIndex = 0.4f;
    Patch down = up;
    down.glide = -9.0f;
    Patch trill = up;
    trill.glide = 0.0f;
    trill.vibratoDepth = 1.2f;
    trill.vibratoRate = 28.0f;
    trill.vibratoDelay = 0.0f;
    Patch cricket = sinePatch(0.004f, 0.1f, 0.02f);
    cricket.amp.sustain = 0.8f;
    cricket.tremoloDepth = 1.0f;
    cricket.tremoloRate = 30.0f;
    Patch drip = sinePatch(0.001f, 0.12f, 0.05f);
    drip.glide = 6.0f;
    drip.pitchEnv = -3.0f;
    drip.pitchDecay = 60.0f;
    Patch bubble = sinePatch(0.002f, 0.04f, 0.02f);
    bubble.glide = 12.0f;
    const Patch patches[6] = {up, down, trill, cricket, drip, bubble};
    const float reverbs[6] = {0.25f, 0.25f, 0.25f, 0.15f, 0.8f, 0.1f};
    for (int i = 0; i < 6; ++i) {
        SynthRack::Track& t = rack_.track(i);
        t.patch = patches[i];
        t.volume = 0.6f;
        t.reverb = reverbs[i];
    }
    rack_.reverb().setRoom(0.7f, 0.4f);
    rack_.compressor().set(-6.0f, 2.0f);
    rack_.masterGain = 0.9f;
    for (std::size_t i = 0; i < crickets_.size(); ++i) {
        crickets_[i] = {4200.0f + rng_.next() * 900.0f, rng_.bi() * 0.8f, 0.55f + rng_.next() * 0.6f};
        cricketWait_[i] = rng_.next() * SynthRate;
    }
}

void Ambience::setLevel(Layer layer, float level) {
    if (layer >= 0 && layer < LayerCount) target_[static_cast<std::size_t>(layer)] = std::clamp(level, 0.0f, 1.0f);
}

void Ambience::schedule(int frames) {
    const std::uint64_t now = rack_.now();
    const double f = static_cast<double>(frames);
    // Birdsong: a bird sings a short phrase of chirps, then another answers from somewhere else.
    const float birds = level_[Birds];
    birdWait_ -= f;
    if (birds > 0.03f && birdWait_ <= 0) {
        const float base = 2600.0f + rng_.next() * 2600.0f;
        const int notes = 2 + rng_.range(6);
        const float pan = rng_.bi() * 0.85f;
        const int kind = rng_.range(3);
        double t = 0;
        const float noteLen = 0.04f + rng_.next() * 0.08f, gap = 0.03f + rng_.next() * 0.07f;
        for (int i = 0; i < notes; ++i) {
            const int track = kind == 2 ? TBirdTrill : ((i + kind) % 2 == 0 ? TBirdUp : TBirdDown);
            const float hz = base * (1.0f + 0.12f * std::sin(static_cast<float>(i) * 1.7f)) * (i == notes - 1 ? 0.85f : 1.0f);
            rack_.noteHz(track, hz, (0.25f + 0.25f * rng_.next()) * birds, noteLen, now + static_cast<std::uint64_t>(t * SynthRate), pan);
            t += noteLen + gap;
        }
        birdWait_ = (t + 0.8 + rng_.next() * 4.0 / std::max(0.2f, birds)) * SynthRate;
    }
    // Crickets: each one chirps on its own steady beat.
    const float insects = level_[Insects];
    const int active = static_cast<int>(std::ceil(insects * 4.0f - 0.01f));
    for (int i = 0; i < 4; ++i) {
        double& w = cricketWait_[static_cast<std::size_t>(i)];
        w -= f;
        if (w > 0) continue;
        const Cricket& c = crickets_[static_cast<std::size_t>(i)];
        w = (c.interval + rng_.next() * 0.08f) * SynthRate;
        if (i >= active) continue;
        rack_.noteHz(TCricket, c.hz, 0.18f * insects, 0.11f + rng_.next() * 0.05f, now, c.pan);
    }
    // Cave drips, and bubbles in water.
    const float drips = level_[Drips];
    dripWait_ -= f;
    if (drips > 0.03f && dripWait_ <= 0) {
        rack_.noteHz(TDrip, 900.0f + rng_.next() * 1500.0f, 0.45f * drips, 0.05f, now, rng_.bi() * 0.9f);
        dripWait_ = (0.3 + rng_.next() * 2.6 / std::max(0.2f, drips)) * SynthRate;
    }
    const float water = level_[Water];
    bubbleWait_ -= f;
    if (water > 0.05f && bubbleWait_ <= 0) {
        rack_.noteHz(TBubble, 300.0f + rng_.next() * 600.0f, 0.2f * water, 0.03f, now, rng_.bi() * 0.6f);
        bubbleWait_ = (0.15 + rng_.next() * 1.6 / std::max(0.2f, water)) * SynthRate;
    }
}

void Ambience::render(float* out, int frames) {
    float l[SynthRack::BlockFrames], r[SynthRack::BlockFrames];
    int done = 0;
    while (done < frames) {
        const int n = std::min(SynthRack::BlockFrames, frames - done);
        // Levels glide over a couple of seconds.
        const float glide = 1.0f - std::exp(-static_cast<float>(n) / (1.5f * SynthRate));
        for (std::size_t i = 0; i < LayerCount; ++i) level_[i] += (target_[i].load() - level_[i]) * glide;
        schedule(n);
        rack_.renderSplit(l, r, n);

        // Slow-moving parameters of the noise beds, once a block.
        if (rng_.chance(n / (2.5f * SynthRate))) windGustTarget_ = 0.2f + rng_.next() * 0.8f;
        windGust_ += (windGustTarget_ - windGust_) * (n / (1.2f * SynthRate));
        windCut_ = std::clamp(windCut_ + rng_.bi() * 25.0f + (350.0f + 600.0f * windGust_ - windCut_) * 0.01f, 200.0f, 1400.0f);
        float wg, wk, wg2, wk2, ag, ak, lg, lk;
        SvfFilter::coefficients(windCut_, 0.35f, wg, wk);
        SvfFilter::coefficients(windCut_ * 1.12f, 0.35f, wg2, wk2);
        SvfFilter::coefficients(650.0f, 0.1f, ag, ak);
        SvfFilter::coefficients(2600.0f, 0.15f, lg, lk);
        if (rng_.chance(n / (0.7f * SynthRate))) leafEnv_ = rng_.next() * rng_.next();
        const float wind = level_[Wind] * (0.15f + 0.85f * windGust_) * 0.55f;
        const float leaves = level_[Leaves] * (0.15f + 0.85f * leafEnv_) * 0.22f;
        const float water = level_[Water];
        for (int i = 0; i < n; ++i) {
            waterPhase_ += 1.0f / SynthRate;
            const float lap = 0.55f + 0.45f * std::sin(kTau * 0.31f * waterPhase_) * std::sin(kTau * 0.13f * waterPhase_ + 1.0f);
            float sl = l[i], sr = r[i];
            if (wind > 0.001f) {
                sl += windL_.process(rng_.bi(), wg, wk, FilterMode::BandPass) * wind;
                sr += windR_.process(rng_.bi(), wg2, wk2, FilterMode::BandPass) * wind;
            }
            if (water > 0.001f) {
                sl += waterL_.process(rng_.bi(), ag, ak, FilterMode::LowPass) * water * lap * 0.35f;
                sr += waterR_.process(rng_.bi(), ag, ak, FilterMode::LowPass) * water * (1.1f - lap) * 0.35f;
            }
            if (leaves > 0.001f) {
                sl += leafL_.process(rng_.bi(), lg, lk, FilterMode::BandPass) * leaves;
                sr += leafR_.process(rng_.bi(), lg, lk, FilterMode::BandPass) * leaves;
            }
            out[(done + i) * 2] += sl;
            out[(done + i) * 2 + 1] += sr;
        }
        done += n;
    }
}

std::vector<float> Ambience::renderOffline(float seconds) {
    const int frames = static_cast<int>(seconds * SynthRate);
    std::vector<float> out(static_cast<std::size_t>(frames) * 2, 0.0f);
    // Settle the levels straight away offline.
    for (std::size_t i = 0; i < LayerCount; ++i) level_[i] = target_[i].load();
    render(out.data(), frames);
    return out;
}

} // namespace ke
