#pragma once
#include "Performance.hpp"
#include <limits>

namespace foundsound {
enum Control { C_START, C_END, C_LOOP, C_GRAIN, C_DIRECTION, C_SLICE, C_GRID };

struct PlaybackControls {
    PerformanceSettings performance;
    CycleExchange* cycleSource = nullptr;
    bool pitchLock = false;
    float start = 0.f, end = 1.f, pitch = 0.f, duration = 1.f;
    float crossfadeMs = 2.f;
    bool loop = false, stretch = false, crossfade = false, brownianRandomStart = false;
    PlayMode mode = PlayMode::Forward;
};

struct PlaybackInput {
    struct Signal { float gate = 0.f, pitch = 0.f; };
    const Sample* sample = nullptr;
    std::array<Signal, 8> channels{};
    int triggerChannels = 0, pitchChannels = 0;
};

struct GateDetector {
    enum State { Low, High, Unknown };
    State state = Unknown;
    bool process(float voltage) {
        if (!std::isfinite(voltage)) voltage = 0.f;
        if (state == Unknown) {
            if (voltage >= 1.f) state = High;
            else if (voltage <= .1f) state = Low;
            return false;
        }
        if (state == High) { if (voltage <= .1f) state = Low; return false; }
        if (voltage >= 1.f) { state = High; return true; }
        return false;
    }
};

class SampleEngine {
    struct Voice {
        Player player;
        PerformanceVoice performance;
        GateDetector trigger;
        std::array<float, 2> lastRendered{}, stopOutput{};
        float stopPhase = 0.f;
    };

    std::array<Voice, 8> voices;
    Voice audition;
    GateDetector clockTrigger, resetTrigger;
    SliceMapCache geometry;
    SourceBoundsCache sourceBounds;
    const Sample* observedSample = nullptr;
    OutputLimiter limiter;
    uint64_t audioFrame = 0;
    double rate = 0.;
    float gain = 1.f, targetGain = 1.f, gainDb = 0.f, gainSmoothing = 1.f;
    float stopStep = 1.f;
    bool previousClock = false;
    int previousPpqn = 1;
    unsigned playingMask = 0, renderingMask = 0;
    int channelCount = 1, displayedVoice = 0;
    double maximumSpan = 0.;
    float previousStart = 0.f, previousEnd = 1.f;

    void stopVoices() {
        unsigned pending = renderingMask;
        while (pending) {
            int channel = __builtin_ctz(pending); pending &= pending - 1;
            stop(voices[channel]);
        }
        playingMask = 0;
    }

    static void clearOutput(Voice& state) {
        state.lastRendered = state.stopOutput = {};
        state.stopPhase = 0.f;
    }

    static void stop(Voice& state) {
        auto& performance = state.performance;
        if (!state.player.playing && !performance.cycling && !performance.sequencing && !performance.grains.active &&
                !performance.prepared && !performance.preparedReady && !performance.preparedProcessing &&
                !performance.releaseActive && performance.sequencePeriod == 0. &&
                performance.previous == std::array<float, 2>{}) return;
        if (state.player.playing) {
            state.stopOutput = state.lastRendered;
            for (auto& value : state.stopOutput) if (!std::isfinite(value)) value = 0.f;
            state.stopPhase = 1.f;
        }
        performance.stop(state.player);
        performance.grains.active = false;
        performance.previous = {};
    }

    std::array<float, 2> finish(Voice& state, std::array<float, 2> frame) const {
        if (state.stopPhase > 0.f) {
            state.stopPhase = std::max(0.f, state.stopPhase - stopStep);
            float weight = state.stopPhase * state.stopPhase * (3.f - 2.f * state.stopPhase);
            for (int channel = 0; channel < 2; ++channel) frame[channel] += state.stopOutput[channel] * weight;
            if (state.stopPhase == 0.f) state.stopOutput = {};
        }
        state.lastRendered = frame;
        return frame;
    }

    std::array<float, 2> render(Voice& state, const Sample* sample, float pitchCv) {
        const auto& settings = controls.performance;
        bool grain = settings.values[GRAIN_ENABLED] > .5f;
        bool sliced = settings.values[SLICE_COUNT] >= .5f;
        PlayMode mode = availableMode(controls.mode, sliced);
        bool locked = controls.pitchLock && controls.loop && !sliced;
        float pitch = (controls.stretch && !grain && !locked ? 0.f : controls.pitch) + pitchCv * 12.f;
        if (!std::isfinite(pitch)) pitch = 0.f;
        const auto* bounds = !grain && !sliced && !locked && sample && !sample->left.empty()
            ? &sourceBounds.get(*sample, controls.start, controls.end) : nullptr;
        if (!sliced && !grain && !locked && !state.performance.cycling && state.performance.transition >= 1.f &&
                !state.performance.sequencing && !state.performance.grainMode)
            return state.player.tick(sample, rate, controls.start, controls.end, pitch,
                controls.loop, reversedAudio(mode, false), controls.stretch, controls.duration, controls.crossfade, controls.crossfadeMs, bounds, mode == PlayMode::Pendulum);
        return state.performance.tick(state.player, geometry, sample, rate, controls.start, controls.end,
            pitch, controls.loop, mode, controls.stretch, controls.duration, controls.crossfade, settings,
            clockConnected ? clock.bpm : settings.values[TARGET_BPM], clockConnected, clock.beat,
            controls.crossfadeMs, audioFrame, bounds, controls.cycleSource, controls.pitchLock, controls.brownianRandomStart);
    }

    void resetVoice(Voice& state, const Sample* sample) {
        bool wasPlaying = state.player.playing;
        clearOutput(state);
        bool sliced = controls.performance.values[SLICE_COUNT] >= .5f;
        PlayMode mode = availableMode(controls.mode, sliced);
        state.player.start(sample, controls.start, controls.end, reversedAudio(mode, sliced));
        state.player.playing = wasPlaying && sample;
        auto& performance = state.performance;
        performance.cycle.reset(); performance.cycling = false;
        performance.clearPlayback();
        performance.index = 0;
        performance.untilTick = 0.;
        performance.nextClockBeat = clock.beat;
        performance.sequencing = performance.sequenceFinished = performance.sliceSounding = false;
        if (mode != PlayMode::Brownian || !controls.brownianRandomStart)
            performance.traversal.randomState = performance.traversal.seed;
        performance.grains.reset();
        performance.grains.position = state.player.position;
        performance.resetGrainPending = controls.performance.values[GRAIN_ENABLED] > .5f;
    }

public:
    PlaybackControls controls;
    PlaybackInput input;
    PlaybackClock clock;
    bool clockConnected = false, auditionHeld = false, auditionGated = false;
    bool auditionAssigned = false;
    bool polyphonic = false;
    const Sample* auditionSample = nullptr;

    SampleEngine() {
        for (size_t channel = 0; channel < voices.size(); ++channel) {
            voices[channel].performance.traversal.randomState = voices[channel].performance.traversal.seed = 0x91e10da5u ^ uint32_t((channel + 1) * 0x9e3779b9u);
            voices[channel].performance.cycle.reader = int(channel * 2);
        }
        audition.performance.traversal.randomState = audition.performance.traversal.seed = 0xa341316cu;
        audition.performance.cycle.reader = 16;
    }

    void prepare(double sampleRate) {
        rate = sampleRate;
        for (auto& voice : voices) {
            voice.player.prepareStretch(rate);
            voice.performance.clearPlayback();
            for (auto& slice : voice.performance.slicePlayers) slice.prepareStretch(rate);
        }
        audition.player.prepareStretch(rate);
        audition.performance.clearPlayback();
        for (auto& slice : audition.performance.slicePlayers) slice.prepareStretch(rate);
        limiter.prepare(rate);
        gainSmoothing = rate > 0. ? float(1. - std::exp(-1. / (.002 * rate))) : 1.f;
        stopStep = std::isfinite(rate) && rate > 0. ? float(1. / std::max(1., .002 * rate)) : 1.f;
    }

    void stopAll() {
        stopVoices();
        stopAudition();
    }

    void reset() {
        stopAll();
        clock.reset();
        clockTrigger = resetTrigger = {};
        for (auto& voice : voices) {
            voice.trigger = {};
            voice.performance.traversal.randomState = voice.performance.traversal.seed;
            clearOutput(voice);
        }
        audition.performance.traversal.randomState = audition.performance.traversal.seed;
        playingMask = renderingMask = 0;
        channelCount = 1; displayedVoice = 0; polyphonic = false;
        gain = targetGain = 1.f;
        gainDb = 0.f;
        geometry.clear();
        sourceBounds.clear();
        clockConnected = previousClock = false;
        clearOutput(audition);
        limiter.prepare(rate);
    }

    void startAudition(const Sample* sample, bool assigned, bool gated) {
        stop(audition);
        auditionSample = sample;
        auditionAssigned = assigned;
        auditionGated = gated;
        auditionHeld = sample != nullptr;
        if (!sample) return;
        bool sliced = controls.performance.values[SLICE_COUNT] >= .5f;
        audition.player.start(sample, assigned ? controls.start : 0.f, assigned ? controls.end : 1.f,
            assigned && reversedAudio(availableMode(controls.mode, sliced), sliced));
        if (input.sample && input.sample->sameSound(*sample) && playing()) stopVoices();
    }

    void releaseAudition() {
        auditionHeld = false;
        if (auditionGated) stop(audition);
    }

    void stopAudition() { stop(audition); auditionHeld = false; }
    bool auditionPlaying() const { return audition.player.playing; }
    bool playing() const { return playingMask != 0; }
    bool triggerPending() const {
        int count = polyphonic ? std::clamp(std::min(input.triggerChannels, input.pitchChannels), 1, 8) : 1;
        for (int channel = 0; channel < count && channel < input.triggerChannels; ++channel)
            if (voices[channel].trigger.state == GateDetector::Low && input.channels[channel].gate >= 1.f) return true;
        return false;
    }
    bool resetPending(float gate) const { return resetTrigger.state == GateDetector::Low && gate >= 1.f; }
    double position() const { return voices[displayedVoice].player.position; }
    double auditionPosition() const { return audition.player.position; }

    std::array<float, 2> tick(bool connected, float clockGate, int ppqn, float resetGate) {
        ++audioFrame;
        if (connected != previousClock || (connected && ppqn != previousPpqn)) {
            clock.reset();
            clockTrigger = {};
            for (int channel = 0; channel < channelCount; ++channel)
                voices[channel].performance.nextClockBeat = voices[channel].performance.grains.nextClockBeat = -1.;
            audition.performance.nextClockBeat = audition.performance.grains.nextClockBeat = -1.;
        }
        clockConnected = previousClock = connected;
        previousPpqn = ppqn;
        const auto& settings = controls.performance;
        if (connected) clock.tick(rate, clockTrigger.process(clockGate), ppqn, settings.values[TARGET_BPM]);

        if (observedSample != input.sample) {
            observedSample = input.sample;
            geometry.clear();
            sourceBounds.clear();
            stopVoices();
            polyphonic = false;
            maximumSpan = input.sample && input.sample->rate > 0 && !input.sample->left.empty()
                ? .05 * input.sample->rate / double(input.sample->left.size()) : 0.;
        }
        int requested = std::clamp(std::min(input.triggerChannels, input.pitchChannels), 1, 8);
        if (requested < 2 || !controls.loop || maximumSpan <= 0. || !std::isfinite(controls.start) ||
                !std::isfinite(controls.end) || controls.end <= controls.start) polyphonic = false;
        else if (!polyphonic) {
            // Endpoints are stored as floats; roundoff must not reject an exact 50 ms selection.
            polyphonic = double(controls.end) - controls.start <= maximumSpan + std::numeric_limits<float>::epsilon();
        }
        if (polyphonic && double(controls.end) - controls.start > maximumSpan) {
            if (controls.start != previousStart && controls.end == previousEnd) {
                controls.start = float(double(controls.end) - maximumSpan);
                if (double(controls.end) - controls.start > maximumSpan)
                    controls.start = std::nextafter(controls.start, 1.f);
            } else {
                controls.end = float(double(controls.start) + maximumSpan);
                if (double(controls.end) - controls.start > maximumSpan)
                    controls.end = std::nextafter(controls.end, 0.f);
            }
        }
        previousStart = controls.start; previousEnd = controls.end;
        int count = polyphonic ? requested : 1;
        if (count != channelCount) {
            for (int channel = count; channel < channelCount; ++channel) {
                stop(voices[channel]); voices[channel].trigger = {};
                playingMask &= ~(1u << channel);
            }
            for (int channel = channelCount; channel < count; ++channel)
                voices[channel].trigger.state = voices[0].trigger.state == GateDetector::Unknown ? GateDetector::Unknown : GateDetector::Low;
            channelCount = count;
        }
        bool resetRequested = resetTrigger.process(resetGate);
        for (int channel = 0; channel < channelCount; ++channel) {
            auto& voice = voices[channel];
            bool triggered = voice.trigger.process(channel < input.triggerChannels ? input.channels[channel].gate : 0.f);
            if (triggered && input.sample && !(auditionHeld && auditionSample && input.sample->sameSound(*auditionSample))) {
                bool sliced = settings.values[SLICE_COUNT] >= .5f;
                bool reverse = reversedAudio(availableMode(controls.mode, sliced), sliced);
                if (settings.values[GRAIN_ENABLED] <= .5f && settings.values[SLICE_COUNT] < .5f && !voice.performance.grainMode &&
                        !(controls.pitchLock && controls.loop))
                    voice.player.retrigger(input.sample, rate, controls.start, controls.end, reverse, controls.loop);
                else voice.player.start(input.sample, controls.start, controls.end, reverse);
                playingMask |= 1u << channel;
                renderingMask |= 1u << channel;
                displayedVoice = channel;
            }
        }
        if (resetRequested) {
            for (int channel = 0; channel < channelCount; ++channel)
                resetVoice(voices[channel], input.sample);
            if (auditionAssigned) resetVoice(audition, auditionSample);
        }

        if (settings.gainDb != gainDb) {
            gainDb = settings.gainDb;
            targetGain = std::pow(10.f, gainDb / 20.f);
        }
        gain += (targetGain - gain) * gainSmoothing;
        std::array<float, 2> output{};
        unsigned pending = renderingMask;
        while (pending) {
            int channel = __builtin_ctz(pending); pending &= pending - 1;
            auto& voice = voices[channel];
            auto frame = voice.player.playing ? render(voice, input.sample, input.channels[channel].pitch) : std::array<float, 2>{};
            for (auto& value : frame) value *= gain;
            frame = finish(voice, frame);
            for (int side = 0; side < 2; ++side) output[side] += frame[side];
            if (!voice.player.playing) {
                playingMask &= ~(1u << channel);
                if (voice.stopPhase == 0.f) renderingMask &= ~(1u << channel);
            }
        }
        if (playingMask && !(playingMask & (1u << displayedVoice))) displayedVoice = __builtin_ctz(playingMask);

        if (auditionPlaying() || audition.stopPhase > 0.f) {
            std::array<float, 2> preview{};
            if (auditionPlaying()) {
                if (auditionAssigned) {
                    preview = render(audition, auditionSample, input.channels[0].pitch);
                    for (auto& value : preview) value *= gain;
                } else preview = audition.player.tick(auditionSample, rate, 0.f, 1.f, 0.f, false, false);
            }
            preview = finish(audition, preview);
            for (int channel = 0; channel < 2; ++channel) output[channel] += preview[channel];
        } else audition.lastRendered = {};
        return limiter.tick(output);
    }
};
}
