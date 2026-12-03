#pragma once
#include "Grain.hpp"
#include "Slicing.hpp"

namespace foundsound {
struct PerformanceVoice {
    GranularVoice grains;
    CycleVoice cycle;
    bool cycling = false;
    SliceMap slices;
    const SliceMapCache* sliceSource = nullptr;
    uint64_t sliceRevision = 0, seenStarts = 0;
    SliceTraversal traversal;
    const Sample* last = nullptr;
    float activeStart = 0.f, activeEnd = 1.f;
    std::array<Player, 2> slicePlayers;
    int releasePlayer = 0, preparedPlayer = 1;
    bool sliceSounding = false, prepared = false, preparedReady = false;
    bool preparedProcessing = false, releaseActive = false;
    float releasePhase = 1.f;
    float preparedStart = 0.f, preparedEnd = 1.f;
    bool preparedReverse = false, preparedStretch = false, preparedLoop = false;
    PlayMode preparedMode = PlayMode::Forward;
    int preparationDelay = 0;
    float releaseStart = 0.f, releaseEnd = 1.f;
    bool releaseReverse = false, releaseStretch = false, releaseLoop = false;
    double untilTick = 0., nextClockBeat = 0.;
    double sequenceRate = 0., sequenceBpm = 0., sequencePeriod = 0.;
    int sequenceGrid = -1, index = 0;
    bool wasExternal = false, sequenceFinished = false, sequencing = false, grainMode = false;
    bool resetGrainPending = false;
    std::array<float, 2> previous{}, outgoing{};
    float transition = 1.f;

    void clearPlayback();
    void stop(Player& player);
    std::array<float, 2> tick(Player& player, SliceMapCache& geometry, const Sample* sample, double rate,
        float start, float end, float pitch, bool loop, PlayMode selectedMode, bool stretch, float ratio, bool crossfade,
        const PerformanceSettings& settings, double bpm, bool external, double clockBeat, float crossfadeMs,
        uint64_t frame, const SourceBounds* bounds, CycleExchange* cycleSource = nullptr, bool pitchLock = false, bool brownianRandomStart = false);
};

struct PlaybackClock {
    double elapsed = 0., interval = 0., beat = -1., bpm = 120.;
    uint64_t pulses = 0;
    int resolution = 1;
    void reset() { elapsed = interval = 0.; beat = -1.; pulses = 0; }
    void tick(double rate, bool edge, int ppqn, double fallbackBpm) {
        if (ppqn != resolution) { reset(); resolution = ppqn; }
        elapsed += 1. / rate;
        if (edge) {
            if (pulses && elapsed >= .005 && elapsed <= 4.) interval = elapsed;
            elapsed = 0.; ++pulses;
        }
        bpm = interval > 0. ? std::clamp(60. / (interval * ppqn), 20., 300.) : fallbackBpm;
        if (pulses) beat = (double(pulses - 1) + (interval > 0. ? std::min(.999999, elapsed / interval) : 0.)) / ppqn;
    }
};
}
