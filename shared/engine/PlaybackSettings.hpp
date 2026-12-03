#pragma once
#include "Audio.hpp"

namespace foundsound {
enum class PlayMode { Forward, Reverse1, Reverse2, Pendulum, Brownian, Random, RandomReverse, ReverseRandom };
inline constexpr std::array<const char*, 8> playModeNames{{"Forward", "Reverse 1", "Reverse 2", "Pendulum", "Brownian", "Random", "RND-REV", "REV-RND"}};
inline PlayMode availableMode(PlayMode mode, bool sliced) {
    if (mode < PlayMode::Forward || mode > PlayMode::ReverseRandom) return PlayMode::Forward;
    if (sliced) return mode;
    return mode == PlayMode::Reverse2 ? PlayMode::Reverse1 : mode >= PlayMode::Brownian ? PlayMode::Forward : mode;
}
inline bool reversedAudio(PlayMode mode, bool sliced) {
    return mode == PlayMode::Reverse2 || mode == PlayMode::RandomReverse || (!sliced && mode == PlayMode::Reverse1);
}
enum Feature { SLICE_COUNT, SLICE_GRID, GRAIN_POSITION, GRAIN_SIZE, GRAIN_DENSITY, GRAIN_SCATTER,
    SLICE_METHOD, TARGET_BPM, SOURCE_BPM, FIRST_BEAT, GRAIN_ENABLED, GRAIN_SHAPE, GRAIN_SPREAD,
    GRAIN_SCAN, GRAIN_DIRECTION, GRAIN_RANDOM, GRAIN_SYNC, GRAIN_GRID, FEATURE_COUNT };
struct FeatureSpec { const char* name; const char* unit; float low, high, initial; bool discrete; };
inline constexpr std::array<FeatureSpec, FEATURE_COUNT> featureSpecs{{
    {"Slices", "", 0, 8, 0, true}, {"Grid", "", 0, 14, 7, true},
    {"Grain position", "%", 0, 1, .5f, false}, {"Grain size", " ms", 1, 4000, 80, true},
    {"Grain density", " /s", 1, 130.812783f, 20, false}, {"Grain scatter", "%", 0, 1, 0, false},
    {"Slice boundaries", "", 0, 4, 4, true}, {"Playback tempo", " BPM", 20, 300, 120, false},
    {"Source tempo", " BPM", 20, 300, 120, false}, {"First beat", "%", 0, 1, 0, false},
    {"Granular playback", "", 0, 1, 0, true}, {"Grain envelope", "%", 0, 1, .25f, false},
    {"Grain stereo spread", "%", 0, 1, 0, false}, {"Grain scan speed", "x", -4, 4, 0, false},
    {"Grain direction", "", 0, 2, 0, true}, {"Random grain timing", "", 0, 1, 0, true},
    {"Grain clock sync", "", 0, 1, 1, true}, {"Grain grid", "", 0, 17, 7, true}
}};
inline constexpr std::array<const char*, 18> gridLabels{{"1/4 D", "1/4", "1/4 T", "1/8 D", "1/8", "1/8 T", "1/16 D", "1/16", "1/16 T", "1/32 D", "1/32", "1/32 T", "1/64 D", "1/64", "1/64 T", "1/128 D", "1/128", "1/128 T"}};
inline constexpr std::array<double, 18> gridBeats{{1.5, 1., 2./3., .75, .5, 1./3., .375, .25, 1./6., .1875, .125, 1./12., 3./32., 1./16., 1./24., 3./64., 1./32., 1./48.}};
struct PerformanceSettings {
    std::array<float, FEATURE_COUNT> values{};
    std::array<float, 257> markers{};
    int markerCount = 0;
    float gainDb = 0.f;
    int scatterSpeed = 0;
    bool present = false;
    PerformanceSettings() {
        for (int i = 0; i < FEATURE_COUNT; ++i) values[i] = featureSpecs[i].initial;
        markers.fill(-1.f);
    }
    explicit PerformanceSettings(const Sample::Analysis& analysis) : PerformanceSettings() {
        if (analysis.beatsReady && analysis.bpm > 0.) {
            values[SOURCE_BPM] = values[TARGET_BPM] = float(analysis.bpm);
            values[FIRST_BEAT] = float(analysis.firstBeat);
        }
        present = true;
        sanitize();
    }
    void sanitize(bool sanitizeMarkers = true);
    bool operator==(const PerformanceSettings& o) const {
        return values == o.values && markers == o.markers && markerCount == o.markerCount &&
            gainDb == o.gainDb && scatterSpeed == o.scatterSpeed && present == o.present;
    }
    bool operator!=(const PerformanceSettings& o) const { return !(*this == o); }
};
inline void PerformanceSettings::sanitize(bool sanitizeMarkers) {
    for (int i = 0; i < FEATURE_COUNT; ++i) {
        auto spec = featureSpecs[i];
        values[i] = std::isfinite(values[i]) ? std::clamp(values[i], spec.low, spec.high) : spec.initial;
        if (spec.discrete) values[i] = std::round(values[i]);
    }
    markerCount = std::clamp(markerCount, 0, 256);
    gainDb = std::isfinite(gainDb) ? std::clamp(gainDb, -12.f, 12.f) : 0.f;
    scatterSpeed = std::clamp(scatterSpeed,0,2);
    if (sanitizeMarkers)
        for (auto& point : markers) if (!std::isfinite(point) || point < 0.f || point > 1.f) point = -1.f;
}
}
