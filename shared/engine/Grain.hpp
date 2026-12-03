#pragma once
#include "Sampler.hpp"
#include "Cycle.hpp"
#include "stmlib/dsp/dsp.h"
#include "beads/dsp/granular_player.h"

namespace foundsound {
struct PerformanceSettings;
struct SliceMap;

struct SampleGrain : beads::Grain {
    double position = 0., speed = 1., begin = 0., end = 1., fade = 0.;
    std::array<std::array<float, 2>, 2> gains{};
    std::array<float, 2> monoGains{};

    SampleGrain() { stop(); }
    void Init(float rate) {
        envelope_.Init(rate);
        stop();
    }
    void stop() {
        envelope_.Stop();
        voice_stealing_envelope_.Init();
        remaining_samples_ = 0;
    }
    bool active() const { return !done(); }

    void start(double first, double step, double lower, double upper, double edge,
            float frames, float shape, float gain, float pan, float fractional) {
        position = first + step * fractional;
        speed = step; begin = lower; end = upper; fade = edge;
        if (pan < .5f) {
            pan *= 2.f;
            gains = {{{gain, (1.f - pan) * (1.f + pan) * gain},
                      {0.f, pan * (2.f - pan) * gain}}};
        } else {
            pan = 2.f * (1.f - pan);
            gains = {{{pan * (2.f - pan) * gain, 0.f},
                      {(1.f - pan) * (1.f + pan) * gain, gain}}};
        }
        monoGains = {gains[0][0] + gains[0][1], gains[1][0] + gains[1][1]};
        envelope_.Start(frames, shape, fractional);
        voice_stealing_envelope_.ResetAndPause();
        remaining_samples_ = int(frames);
    }

    std::array<float, 2> tick(const Sample& sample, const CycleVoice* tuning = nullptr) {
        if (!active()) return {};
        float gain = envelope_.Render() * voice_stealing_envelope_.Render();
        LoopRegion region{begin, end, fade, true, speed < 0., true};
        region.lower = size_t(begin);
        region.upper = size_t(std::ceil(end));
        if (position < begin || position >= end) position = region.wrap(position);
        std::array<float, 2> frame;
        if (tuning) {
            double step = speed * 261.6255653005986 / sample.rate;
            frame = tuning->read((position - begin) / (end - begin), step, true);
            position += (end - begin) * step;
        } else {
            frame = region.read(sample, position, true);
            position += speed;
        }
        for (auto& value : frame) value *= gain;
        --remaining_samples_;
        if (done()) remaining_samples_ = 0;
        if (sample.isMono()) return {frame[0] * monoGains[0], frame[0] * monoGains[1]};
        return {frame[0] * gains[0][0] + frame[1] * gains[0][1],
                frame[0] * gains[1][0] + frame[1] * gains[1][1]};
    }
};

struct SampleGrainPlayer : beads::GranularPlayer<SampleGrain, 32> {
    SampleGrain (&voices())[32] { return grain_; }
};

struct GranularVoice {
    static constexpr int maxGrains = 32;
    SampleGrainPlayer engine;
    SampleGrain (&grains)[maxGrains];
    double countdown = 0., scan = 0., position = 0., elapsed = 0., nextClockBeat = -1.;
    double preparedRate = 0.;
    PlaybackSpeed playbackSpeed;
    uint32_t randomState = 0x91e10da5u;
    float scatterJitter = 0.f, scatterSlice = 0.f;
    bool scatterBackwards = false;
    int scatterMode = 0, scatterCountdown = 0;
    std::array<uint8_t, maxGrains> activeSlots{};
    unsigned activeCount = 0;
    bool active = false, hasSource = false, resetAtBoundary = false;
    GranularVoice() : grains(engine.voices()) {}
    void reset(bool preserve = false);
    float random();
    std::array<float, 2> tick(const Sample& sample, double rate, float start, float end, float pitch,
        bool loop, bool reverse, const PerformanceSettings& settings, double bpm, bool external,
        double clockBeat, bool onset, bool allowSpawn, const SliceMap* slices, int currentSlice, CycleVoice* tuning = nullptr);
};
}
