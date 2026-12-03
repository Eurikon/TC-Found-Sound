#pragma once
#include "PlaybackSettings.hpp"

namespace foundsound {
struct SliceTraversal {
    PlayMode mode = PlayMode::Forward;
    int position = 0;
    bool reverse = false;
    uint32_t seed = 0x91e10da5u, randomState = seed;
    uint32_t random() {
        randomState ^= randomState << 13; randomState ^= randomState >> 17; randomState ^= randomState << 5;
        return randomState;
    }
    void choose(PlayMode next, int count, int step, bool first, bool randomStart);
};
struct SliceMap {
    std::array<float, 257> positions{};
    int count = 0;
};
SliceMap makeSlices(const Sample& sample, float start, float end, const PerformanceSettings& settings);
struct SliceMapCache {
    SliceMap map;
    uint64_t revision = 0;
    bool update(const Sample& sample, float start, float end, const PerformanceSettings& settings, uint64_t frame = 0);
    void clear() { previousSample = nullptr; checkedFrame = 0; }
private:
    // The owner invalidates this non-owning key when its assigned sample changes.
    const Sample* previousSample = nullptr;
    const Sample::Analysis* previousAnalysis = nullptr;
    size_t previousFrames = 0;
    int previousRate = 0;
    uint64_t checkedFrame = 0;
    float previousStart = 0.f, previousEnd = 1.f;
    std::array<float, 4> previousValues{};
    int previousMarkerCount = 0;
    std::array<float, 257> previousMarkers{};
};
}
