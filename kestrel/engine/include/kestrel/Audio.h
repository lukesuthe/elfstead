// Audio output: a small software mixer that plays mono sample buffers (sound effects) and live
// streams (synthesised music, ambience; see Synth.h and Music.h) on the default playback device.
// Uses miniaudio (vendored, public domain).
#pragma once
#include <memory>
#include <vector>

namespace ke {

// Mono samples in [-1, 1].
struct SoundBuffer {
    std::vector<float> samples;
    int sampleRate = 44100;
    float seconds() const { return sampleRate > 0 ? static_cast<float>(samples.size()) / sampleRate : 0.0f; }
};

// Something that makes sound as it plays, e.g. a synthesiser. render() runs on the audio thread:
// it must add `frames` stereo frames (left, right, left, right...) into `out` and must not block.
class AudioStream {
public:
    virtual ~AudioStream() = default;
    virtual void render(float* out, int frames) = 0;
};

class Audio {
public:
    static constexpr int MaxGroups = 4; // e.g. 0 = effects, 1 = music

    Audio();  // opens the default device; if there is none, everything below quietly does nothing
    ~Audio();
    Audio(const Audio&) = delete;
    Audio& operator=(const Audio&) = delete;

    bool available() const;
    static constexpr int SampleRate = 44100;

    // Starts a sound. pitch scales playback speed; pan is -1 (left) .. 1 (right).
    // Returns a voice id for stop()/playing(), or 0 if it could not play.
    int play(std::shared_ptr<const SoundBuffer> sound, float volume = 1.0f, float pitch = 1.0f, float pan = 0.0f,
             int group = 0, bool loop = false);
    // Starts a stream; it plays until stop() (or stopGroup()).
    int playStream(std::shared_ptr<AudioStream> stream, float volume = 1.0f, int group = 0);
    void stop(int voice, float fadeSeconds = 0.05f);
    bool playing(int voice) const;
    void stopGroup(int group, float fadeSeconds = 0.5f);

    // Volume changes glide over ~50 ms so they never click.
    void setGroupVolume(int group, float volume);
    float groupVolume(int group) const;
    void setMasterVolume(float volume);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace ke
