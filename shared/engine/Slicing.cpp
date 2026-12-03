#include "Slicing.hpp"

namespace foundsound {
void SliceTraversal::choose(PlayMode next, int count, int step, bool first, bool randomStart) {
    mode = next; count = std::max(1, count);
    switch (mode) {
        case PlayMode::Forward: position = step % count; break;
        case PlayMode::Reverse1: case PlayMode::Reverse2: position = count - 1 - step % count; break;
        case PlayMode::Pendulum: {
            int cycle = std::max(1, 2 * (count - 1)), phase = step % cycle;
            position = phase < count ? phase : cycle - phase; break;
        }
        case PlayMode::Brownian:
            if (count == 1) position = 0;
            else if (first) position = randomStart ? int((uint64_t(random()) * uint32_t(count)) >> 32) : 0;
            else {
                uint32_t draw = random(), weight = draw & 31u;
                int offset = weight < 4 ? 0 : weight < 16 ? 1 : weight < 22 ? std::min(2, count - 1) :
                    weight < 26 ? -1 : weight < 28 ? -std::min(2, count - 1) : 0;
                if (weight >= 28) {
                    int low = std::max(1, count / 4), high = std::max(low, count / 2);
                    offset = low + int((uint64_t(random()) * uint32_t(high - low + 1)) >> 32);
                    if (draw & 32u) offset = -offset;
                }
                position = (std::clamp(position, 0, count - 1) + offset + count) % count;
            }
            break;
        case PlayMode::Random: case PlayMode::RandomReverse: case PlayMode::ReverseRandom:
            position = int((uint64_t(random()) * uint32_t(count)) >> 32); break;
    }
    reverse = reversedAudio(mode, true) || (mode == PlayMode::ReverseRandom && (random() & 1u));
}
SliceMap makeSlices(const Sample& sample, float start, float end, const PerformanceSettings& settings) {
    SliceMap result;
    if (sample.left.empty()) return result;
    int division = std::clamp(int(settings.values[SLICE_COUNT]), 0, 8);
    result.count = division ? 1 << division : 0;
    start = std::clamp(start, 0.f, std::nextafter(1.f, 0.f));
    float minimumSpan = std::min(.0001f, 1.f / sample.left.size());
    end = std::clamp(end, std::max(std::nextafter(start, 1.f), start + minimumSpan), 1.f);
    result.positions[0] = start;
    if (!result.count) { result.positions[1] = end; return result; }
    result.positions[result.count] = end;
    int method = int(settings.values[SLICE_METHOD]);
    const auto& points = method == 2 ? sample.analysis->changes : sample.analysis->attacks;
    double frames = sample.left.size(), cell = (double(end) - start) / result.count;
    double beat = 60. * sample.rate / std::clamp(double(settings.values[SOURCE_BPM]), 20., 300.) / frames;
    double step = beat;
    if (method == 4) {
        double division = std::exp2(std::round(std::log2(cell / beat)));
        step = division * beat;
        for (double ratio : {2. / 3., 1.5})
            if (std::abs(division * beat * ratio - cell) < std::abs(step - cell)) step = division * beat * ratio;
    }
    for (int i = 1; i < result.count; ++i) {
        double ideal = start + cell * i, point = ideal;
        double tolerance = cell * .49;
        if (settings.markerCount == result.count && settings.markers[i] >= 0.f)
            point = start + settings.markers[i] * (end - start);
        else if (method == 4) {
            double first = settings.values[FIRST_BEAT];
            double aligned = first + std::round((ideal - first) / step) * step;
            if (sample.analysis->bpm > 0. && std::abs(aligned - ideal) <= tolerance) point = aligned;
            if (sample.analysis->ready) {
                double anchor = point, distance = sample.analysis->bpm > 0. ? std::min(tolerance, step * .2) : tolerance;
                for (const auto* candidates : {&sample.analysis->attacks, &sample.analysis->transients}) {
                    auto next = std::lower_bound(candidates->begin(), candidates->end(), anchor * frames);
                    for (int side = 0; side < 2; ++side) {
                        if ((!side && next == candidates->end()) || (side && next == candidates->begin())) continue;
                        double event = side ? *std::prev(next) : *next;
                        if (candidates == &sample.analysis->transients) {
                            auto onset = std::lower_bound(sample.analysis->attacks.begin(), sample.analysis->attacks.end(), event);
                            double refined = event, difference = sample.rate * .025;
                            if (onset != sample.analysis->attacks.end() && std::abs(*onset - event) < difference) {
                                refined = *onset; difference = std::abs(*onset - event);
                            }
                            if (onset != sample.analysis->attacks.begin() && std::abs(*std::prev(onset) - event) < difference) refined = *std::prev(onset);
                            event = refined;
                        }
                        event /= frames;
                        if (std::abs(event - anchor) < distance && std::abs(event - ideal) <= tolerance) {
                            point = event; distance = std::abs(point - anchor);
                        }
                    }
                }
                if (point == anchor) {
                    auto next = std::lower_bound(sample.analysis->changes.begin(), sample.analysis->changes.end(), anchor * frames);
                    if (next != sample.analysis->changes.end() && std::abs(*next / frames - anchor) < distance && std::abs(*next / frames - ideal) <= tolerance) {
                        point = *next / frames; distance = std::abs(point - anchor);
                    }
                    if (next != sample.analysis->changes.begin() && std::abs(*std::prev(next) / frames - anchor) < distance && std::abs(*std::prev(next) / frames - ideal) <= tolerance)
                        point = *std::prev(next) / frames;
                }
            }
        } else if ((method == 1 || method == 2) && sample.analysis->ready && !points.empty()) {
            auto next = std::lower_bound(points.begin(), points.end(), ideal * frames);
            double distance = tolerance;
            if (next != points.end() && std::abs(*next / frames - ideal) < distance) {
                point = *next / frames; distance = std::abs(point - ideal);
            }
            if (next != points.begin() && std::abs(*std::prev(next) / frames - ideal) < distance) point = *std::prev(next) / frames;
        } else if (method == 3) {
            double first = settings.values[FIRST_BEAT];
            double aligned = first + std::round((ideal - first) / beat) * beat;
            if (std::abs(aligned - ideal) <= tolerance) point = aligned;
        }
        double lower = start + cell * (i - .49), upper = start + cell * (i + .49);
        result.positions[i] = float(std::clamp(point, lower, upper));
    }
    return result;
}
bool SliceMapCache::update(const Sample& sample, float start, float end, const PerformanceSettings& settings, uint64_t frame) {
    // Voices share settings during a frame; audition may use another sample.
    if(frame&&checkedFrame==frame&&previousSample==&sample)return false;
    checkedFrame=frame;
    std::array<float, 4> values{settings.values[SLICE_COUNT], settings.values[SLICE_METHOD],
        settings.values[SOURCE_BPM], settings.values[FIRST_BEAT]};
    if (previousSample != &sample || previousAnalysis != sample.analysis.get() ||
            previousFrames != sample.left.size() || previousRate != sample.rate || previousStart != start || previousEnd != end ||
            previousValues != values || previousMarkerCount != settings.markerCount || previousMarkers != settings.markers) {
        map = makeSlices(sample, start, end, settings);
        previousSample = &sample; previousStart = start; previousEnd = end;
        previousAnalysis=sample.analysis.get();previousFrames=sample.left.size();previousRate=sample.rate;
        previousValues = values; previousMarkerCount = settings.markerCount; previousMarkers = settings.markers;
        ++revision;
        return true;
    }
    return false;
}
}
