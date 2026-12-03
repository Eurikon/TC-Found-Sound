#include "Performance.hpp"

namespace foundsound {
void PerformanceVoice::clearPlayback() {
    prepared = preparedReady = preparedProcessing = releaseActive = false;
    sequencePeriod = 0.;
    preparationDelay = 0;
    releasePhase = 1.f;
    for (auto& voice : slicePlayers) voice.playing = false;
}

void PerformanceVoice::stop(Player& player) {
    player.playing = false;
    cycle.reset(); cycling = false;
    clearPlayback();
    sequencing = sequenceFinished = grainMode = sliceSounding = false;
}

std::array<float, 2> PerformanceVoice::tick(Player& player, SliceMapCache& geometry, const Sample* sample, double rate,
        float start, float end, float pitch, bool loop, PlayMode selectedMode, bool stretch, float ratio, bool crossfade,
        const PerformanceSettings& settings, double bpm, bool external, double clockBeat, float crossfadeMs,
        uint64_t frame, const SourceBounds* bounds, CycleExchange* cycleSource, bool pitchLock, bool brownianRandomStart) {
    if (!sample || sample->left.empty() || !player.playing || rate <= 0. || !std::isfinite(rate)) {
        sequencing = false;
        cycle.reset(); cycling = false;
        grains.active = false;
        previous = {};
        last = sample;
        return {};
    }
    bool triggered = last != sample || seenStarts != player.starts;
    bool wantedGrain = settings.values[GRAIN_ENABLED] > .5f;
    bool wantedSlices = settings.values[SLICE_COUNT] >= 1.f;
    PlayMode mode = availableMode(selectedMode, wantedSlices);
    bool reverse = reversedAudio(mode, wantedSlices);
    bool wantsCycle = pitchLock && loop && !wantedSlices;
    if (wantsCycle) stretch = false;
    bool needsStretch = stretch && (std::abs(pitch) > 1e-5f || std::abs(ratio - 1.f) > 1e-6f);
    if (triggered) grains.reset(wantedGrain && grainMode && grains.active && last == sample);
    if (wantedGrain && !grainMode) grains.reset();
    if (triggered) {
        cycle.reset(); cycling = false;
        clearPlayback();
        last = sample;
        seenStarts = player.starts;
        sequencing = sequenceFinished = false;
        untilTick = 0.;
        index = 0;
        nextClockBeat = clockBeat;
    }

    int division = wantedSlices ? std::clamp(int(settings.values[SLICE_GRID]), 0, int(featureSpecs[SLICE_GRID].high)) : -1;
    double tempo = std::isfinite(bpm) ? std::clamp(bpm, 20., 300.) : 120.;
    if (sequenceRate != rate || sequenceBpm != tempo || sequenceGrid != division || sequencePeriod <= 0.) {
        double previousPeriod = sequencePeriod;
        sequencePeriod = rate * 60. / tempo * (division < 0 ? 1. : gridBeats[division]);
        sequenceRate = rate;
        sequenceBpm = tempo;
        sequenceGrid = division;
        if (!external && previousPeriod > 0.) untilTick *= sequencePeriod / previousPeriod;
    }
    bool changed = wantedGrain != grainMode;
    bool grainOnset = false;
    if (changed) {
        grainMode = wantedGrain;
        if (grainMode) grainOnset = true;
        else {
            player.start(sample, start, end, reverse);
            seenStarts = player.starts;
            sequencing = sequenceFinished = false;
        }
    }

    bool waiting = external && clockBeat < 0. && wantedSlices;
    if (wantedSlices || sequencing) {
        if (external != wasExternal) {
            untilTick = 0.;
            nextClockBeat = clockBeat;
            wasExternal = external;
        }
        if (!waiting && (!sequenceFinished || !wantedSlices) &&
                (!wantedSlices || (external ? clockBeat + 1e-9 >= nextClockBeat : untilTick <= 0.) || !sequencing)) {
            if (!wantedSlices) {
                sequencing = sequenceFinished = false;
                if (grainMode) grainOnset = true;
                else player.handover(sample, rate, start, end, pitch, reverse, stretch, ratio, false, -1., loop);
            } else {
                geometry.update(*sample, start, end, settings, frame);
                const auto& next = geometry.map;
                if (!next.count) {
                    player.playing = sequencing = false;
                    return {};
                }
                bool first = !sequencing || traversal.mode != mode;
                if (first) {
                    index = 0;
                    if (!sequencing) untilTick = 0.;
                } else ++index;
                if (sequencing && slices.count != next.count) index %= next.count;
                int steps = mode == PlayMode::Pendulum ? std::max(1, 2 * next.count - (loop ? 2 : 1)) : next.count;
                if (index >= steps) {
                    if (loop) index = 0;
                    else {
                        sequenceFinished = true;
                        index = steps - 1;
                        if (!grainMode) {
                            player.playing = sliceSounding;
                            player.handover(sample, rate, activeStart, activeEnd, pitch, traversal.reverse, stretch, ratio, true);
                        }
                    }
                }
                if (!sequenceFinished) {
                    bool hadSlice = sequencing;
                    bool oldReverse = traversal.reverse, oldLoop = player.looping();
                    float oldStart = activeStart, oldEnd = activeEnd;
                    if (sliceSource != &geometry || sliceRevision != geometry.revision) {
                        slices = next;
                        sliceSource = &geometry;
                        sliceRevision = geometry.revision;
                    }
                    sequencing = true;
                    traversal.choose(mode, slices.count, index, first, brownianRandomStart);
                    activeStart = slices.positions[traversal.position];
                    activeEnd = slices.positions[traversal.position + 1];
                    if (grainMode) grainOnset = true;
                    else {
                        bool ready = prepared && preparedReady && preparedStart == activeStart && preparedEnd == activeEnd &&
                            preparedReverse == traversal.reverse && preparedStretch == stretch && (!needsStretch || preparedProcessing);
                        uint64_t starts = player.starts;
                        if (hadSlice && ready) {
                            std::swap(player, slicePlayers[preparedPlayer]);
                            std::swap(releasePlayer, preparedPlayer);
                            releaseActive = slicePlayers[releasePlayer].playing;
                            releasePhase = 0.f;
                            releaseStart = oldStart;
                            releaseEnd = oldEnd;
                            releaseReverse = oldReverse;
                            releaseLoop = oldLoop;
                            releaseStretch = stretch;
                        } else {
                            player.handover(sample, rate, activeStart, activeEnd, pitch, traversal.reverse, stretch, ratio);
                            releaseActive = false;
                        }
                        player.starts = seenStarts = starts;
                        sliceSounding = true;
                        prepared = preparedReady = preparedProcessing = false;
                        int available = std::max(0, int(sequencePeriod) - (player.stretchLatencyFrames() + 3) / 4 - 10);
                        int delay = std::min(128, available);
                        preparationDelay = stretch ? delay + int(traversal.seed & 3u) * (available - delay) / 3 : 0;
                    }
                    untilTick += sequencePeriod;
                    double interval = gridBeats[division];
                    nextClockBeat = (std::floor((clockBeat + 1e-9) / interval) + 1.) * interval;
                }
            }
        }
        if (sequencing && !waiting && !sequenceFinished) untilTick -= 1.;
    }

    bool nextCycle = wantsCycle && cycle.acquire(cycleSource, sample, 0.);
    if (nextCycle != cycling) {
        changed = true; cycling = nextCycle;
        if (!cycling) cycle.reset();
    }
    std::array<float, 2> output{};
    if (!grainMode && !waiting) {
        if (sequencing) {
            player.playing = sliceSounding;
            output = player.tick(sample, rate, activeStart, activeEnd, pitch, false, traversal.reverse, stretch, ratio, crossfade, crossfadeMs);
            if (releaseActive) {
                auto tail = slicePlayers[releasePlayer].tick(sample, rate, releaseStart, releaseEnd, pitch,
                    releaseLoop, releaseReverse, releaseStretch, ratio, crossfade, crossfadeMs);
                releasePhase = std::min(1.f, releasePhase + float(1. / std::max(1., std::min(.001 * rate, sequencePeriod * .25))));
                float weight = releasePhase * releasePhase * (3.f - 2.f * releasePhase);
                for (int c = 0; c < 2; ++c) output[c] = tail[c] + weight * (output[c] - tail[c]);
                releaseActive = releasePhase < 1.f;
            }
            sliceSounding = player.playing;
            player.playing = !sequenceFinished || sliceSounding || releaseActive;
        } else if (cycling) {
            output = cycle.tick(rate, 261.6255653005986, pitch);
            player.position = cycle.sourcePosition();
        } else if (!wantsCycle) output = player.tick(sample, rate, start, end, pitch, loop, reverse, stretch, ratio, crossfade, crossfadeMs, bounds, mode == PlayMode::Pendulum);

        if (preparationDelay > 0) --preparationDelay;
        else if (sequencing && !sequenceFinished &&
                (!preparedReady || preparedMode != mode || preparedLoop != loop || preparedStretch != stretch || (needsStretch && !preparedProcessing))) {
            bool first = mode != traversal.mode;
            int steps = mode == PlayMode::Pendulum ? std::max(1, 2 * slices.count - (loop ? 2 : 1)) : slices.count;
            int next = first ? 0 : index + 1;
            if (next < steps || loop) {
                if (next >= steps) next = 0;
                auto future = traversal;
                future.choose(mode, slices.count, next, first, brownianRandomStart);
                float a = slices.positions[future.position], b = slices.positions[future.position + 1];
                auto& voice = slicePlayers[preparedPlayer];
                if (!prepared || preparedStart != a || preparedEnd != b || preparedReverse != future.reverse || preparedStretch != stretch) {
                    voice.playing = false;
                    voice.start(sample, a, b, future.reverse);
                    preparedStart = a;
                    preparedEnd = b;
                    preparedReverse = future.reverse;
                    preparedStretch = stretch;
                    prepared = true;
                    preparedReady = !needsStretch;
                    preparedProcessing = false;
                }
                preparedLoop = loop;
                preparedMode = mode;
                if (needsStretch && !preparedProcessing) preparedReady = false;
                if (!preparedReady) {
                    preparedProcessing = true;
                    voice.tick(sample, rate, a, b, pitch, false, future.reverse, stretch, ratio, crossfade, crossfadeMs);
                    if (voice.stretchReady()) preparedReady = true;
                }
            }
        }
    }

    if (grainMode) {
        if (resetGrainPending) {
            grains.resetAtBoundary = true;
            resetGrainPending = false;
        }
        int slice = sequencing ? traversal.position : 0;
        bool ready = !wantsCycle || cycling;
        if (ready) {
            output = grains.tick(*sample, rate, start, end, pitch, sequencing || loop, sequencing ? traversal.reverse : reverse,
                settings, bpm, external, clockBeat, grainOnset, !waiting && !sequenceFinished, sequencing ? &slices : nullptr, slice,
                cycling ? &cycle : nullptr);
            if (cycling) cycle.advanceBlend(rate);
            player.position = grains.position;
            player.playing = grains.hasSource || ((wantedSlices || sequencing) && !sequenceFinished);
        }
    } else if (grains.active) {
        grains.reset();
        grains.active = false;
    }
    if (changed) {
        outgoing = previous;
        transition = 0.f;
    }
    if (transition < 1.f) {
        transition = std::min(1.f, transition + float(1. / (.001 * rate)));
        float weight = transition * transition * (3.f - 2.f * transition);
        for (int c = 0; c < 2; ++c) output[c] = outgoing[c] + weight * (output[c] - outgoing[c]);
    }
    previous = output;
    return output;
}
}
