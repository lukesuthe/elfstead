#define MINIAUDIO_IMPLEMENTATION
#define MA_NO_DECODING
#define MA_NO_ENCODING
#define MA_NO_GENERATION
#define MA_NO_RESOURCE_MANAGER
#define MA_NO_NODE_GRAPH
#define MA_NO_ENGINE
#include "miniaudio.h"

#include "kestrel/Audio.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <mutex>

namespace ke {

namespace {
constexpr int kRate = Audio::SampleRate;

struct Voice {
    int id = 0;
    std::shared_ptr<const SoundBuffer> sound;
    std::shared_ptr<AudioStream> stream; // set instead of `sound` for live streams
    double pos = 0;   // in source samples
    double step = 1;  // source samples per output sample
    float gainL = 1, gainR = 1;
    int group = 0;
    bool loop = false;
    float fade = 1.0f, fadeStep = 0.0f; // fade-out when stopped
};

struct StreamJob {
    std::shared_ptr<AudioStream> stream;
    float gainL, gainR, group0, group1, fade0, fade1; // linear ramps across the block
};
} // namespace

struct Audio::Impl {
    ma_device device{};
    bool ok = false;
    mutable std::mutex mutex;
    std::vector<Voice> voices;
    float groupTarget[MaxGroups] = {1, 1, 1, 1};
    float groupNow[MaxGroups] = {1, 1, 1, 1};
    float master = 1.0f;
    int nextId = 1;
    std::vector<StreamJob> jobs;    // reused each callback
    std::vector<float> streamBuf;

    static void callback(ma_device* dev, void* out, const void*, ma_uint32 frames) {
        static_cast<Impl*>(dev->pUserData)->mix(static_cast<float*>(out), frames);
    }

    void mix(float* out, ma_uint32 frames) {
        std::fill(out, out + frames * 2, 0.0f);
        jobs.clear();
        {
            std::lock_guard<std::mutex> lock(mutex);
            // Group volumes glide towards their targets (about 50 ms).
            float group0[MaxGroups], group1[MaxGroups];
            const float glide = 1.0f - std::exp(-static_cast<float>(frames) / (0.05f * kRate));
            for (int g = 0; g < MaxGroups; ++g) {
                group0[g] = groupNow[g] * master;
                groupNow[g] += (groupTarget[g] - groupNow[g]) * glide;
                group1[g] = groupNow[g] * master;
            }
            for (Voice& v : voices) {
                if (v.stream) {
                    const float f0 = v.fade;
                    if (v.fadeStep > 0) v.fade = std::max(0.0f, v.fade - v.fadeStep * frames);
                    jobs.push_back({v.stream, v.gainL, v.gainR, group0[v.group], group1[v.group], f0, v.fade});
                    continue;
                }
                const std::vector<float>& s = v.sound->samples;
                const double len = static_cast<double>(s.size());
                if (len < 2) {
                    v.fade = 0;
                    continue;
                }
                const float g = group1[v.group];
                for (ma_uint32 i = 0; i < frames; ++i) {
                    if (v.pos >= len - 1) {
                        if (!v.loop) {
                            v.fade = 0;
                            break;
                        }
                        v.pos = std::fmod(v.pos, len - 1);
                    }
                    const std::size_t i0 = static_cast<std::size_t>(v.pos);
                    const float t = static_cast<float>(v.pos - static_cast<double>(i0));
                    const float smp = (s[i0] + (s[i0 + 1] - s[i0]) * t) * v.fade * g;
                    out[i * 2] += smp * v.gainL;
                    out[i * 2 + 1] += smp * v.gainR;
                    v.pos += v.step;
                    if (v.fadeStep > 0) {
                        v.fade -= v.fadeStep;
                        if (v.fade <= 0) {
                            v.fade = 0;
                            break;
                        }
                    }
                }
            }
            voices.erase(std::remove_if(voices.begin(), voices.end(), [](const Voice& v) { return v.fade <= 0; }), voices.end());
        }
        // Streams render outside the lock, so a busy synthesiser never holds up the game thread.
        streamBuf.resize(static_cast<std::size_t>(frames) * 2);
        for (const StreamJob& j : jobs) {
            std::fill(streamBuf.begin(), streamBuf.end(), 0.0f);
            j.stream->render(streamBuf.data(), static_cast<int>(frames));
            const float inv = frames > 0 ? 1.0f / static_cast<float>(frames) : 0.0f;
            for (ma_uint32 i = 0; i < frames; ++i) {
                const float k = static_cast<float>(i) * inv;
                const float g = (j.group0 + (j.group1 - j.group0) * k) * (j.fade0 + (j.fade1 - j.fade0) * k);
                out[i * 2] += streamBuf[i * 2] * g * j.gainL;
                out[i * 2 + 1] += streamBuf[i * 2 + 1] * g * j.gainR;
            }
        }
        jobs.clear(); // drop our references here, not under the lock
        // Soft clip so many overlapping sounds never crackle.
        for (ma_uint32 i = 0; i < frames * 2; ++i) out[i] = std::tanh(out[i]);
    }
};

Audio::Audio() : impl_(std::make_unique<Impl>()) {
    ma_device_config cfg = ma_device_config_init(ma_device_type_playback);
    cfg.playback.format = ma_format_f32;
    cfg.playback.channels = 2;
    cfg.sampleRate = kRate;
    cfg.dataCallback = &Impl::callback;
    cfg.pUserData = impl_.get();
    if (ma_device_init(nullptr, &cfg, &impl_->device) == MA_SUCCESS) {
        if (ma_device_start(&impl_->device) == MA_SUCCESS) impl_->ok = true;
        else ma_device_uninit(&impl_->device);
    }
}

Audio::~Audio() {
    if (impl_->ok) ma_device_uninit(&impl_->device);
}

bool Audio::available() const { return impl_->ok; }

namespace {
void panGains(float pan, float volume, float& l, float& r) { // constant-power pan
    pan = std::clamp(pan, -1.0f, 1.0f);
    const float a = (pan + 1.0f) * 0.25f * 3.14159265f;
    l = std::cos(a) * 1.4142f * volume;
    r = std::sin(a) * 1.4142f * volume;
}
} // namespace

int Audio::play(std::shared_ptr<const SoundBuffer> sound, float volume, float pitch, float pan, int group, bool loop) {
    if (!impl_->ok || !sound || sound->samples.size() < 2) return 0;
    Voice v;
    v.sound = std::move(sound);
    v.step = static_cast<double>(v.sound->sampleRate) / kRate * std::max(0.05f, pitch);
    panGains(pan, volume, v.gainL, v.gainR);
    v.group = std::clamp(group, 0, MaxGroups - 1);
    v.loop = loop;
    std::lock_guard<std::mutex> lock(impl_->mutex);
    v.id = impl_->nextId++;
    impl_->voices.push_back(std::move(v));
    return impl_->voices.back().id;
}

int Audio::playStream(std::shared_ptr<AudioStream> stream, float volume, int group) {
    if (!impl_->ok || !stream) return 0;
    Voice v;
    v.stream = std::move(stream);
    v.gainL = v.gainR = volume;
    v.group = std::clamp(group, 0, MaxGroups - 1);
    std::lock_guard<std::mutex> lock(impl_->mutex);
    v.id = impl_->nextId++;
    impl_->voices.push_back(std::move(v));
    return impl_->voices.back().id;
}

void Audio::stop(int voice, float fadeSeconds) {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    for (Voice& v : impl_->voices)
        if (v.id == voice) v.fadeStep = 1.0f / std::max(1.0f, fadeSeconds * kRate);
}

void Audio::stopGroup(int group, float fadeSeconds) {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    for (Voice& v : impl_->voices)
        if (v.group == group) v.fadeStep = 1.0f / std::max(1.0f, fadeSeconds * kRate);
}

bool Audio::playing(int voice) const {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    for (const Voice& v : impl_->voices)
        if (v.id == voice) return true;
    return false;
}

void Audio::setGroupVolume(int group, float volume) {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    impl_->groupTarget[std::clamp(group, 0, MaxGroups - 1)] = std::max(0.0f, volume);
}
float Audio::groupVolume(int group) const {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    return impl_->groupTarget[std::clamp(group, 0, MaxGroups - 1)];
}
void Audio::setMasterVolume(float volume) {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    impl_->master = std::max(0.0f, volume);
}

} // namespace ke
