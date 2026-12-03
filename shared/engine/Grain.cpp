#include "Grain.hpp"
#include "Slicing.hpp"

namespace foundsound {
void GranularVoice::reset(bool preserve) {
    scatterCountdown=0;resetAtBoundary=false;
    if(!preserve) {
        if(preparedRate>0.)engine.Reset();else for(auto& grain:grains)grain.stop();
        activeCount=0;
    }
    hasSource=false;
    countdown=scan=elapsed=0.;nextClockBeat=-1.;active=true;
}
float GranularVoice::random() {
    randomState ^= randomState << 13; randomState ^= randomState >> 17; randomState ^= randomState << 5;
    return float(randomState >> 8) * (1.f / 16777216.f);
}
std::array<float, 2> GranularVoice::tick(const Sample& sample, double rate, float start, float end,
        float pitch, bool loop, bool reverse, const PerformanceSettings& settings, double bpm, bool external,
        double clockBeat, bool onset, bool allowSpawn, const SliceMap* slices, int currentSlice, CycleVoice* tuning) {
    if (onset) {
        countdown = elapsed = 0.; nextClockBeat = clockBeat; active = true;
        if (!slices || settings.values[GRAIN_SCATTER] <= 0.f) scan = 0.;
    }
    if (!active || sample.left.empty() || rate <= 0. || !std::isfinite(rate)) return {};
    start = std::isfinite(start) ? std::clamp(start,0.f,1.f) : 0.f;
    end = std::isfinite(end) ? std::clamp(end,start,1.f) : 1.f;
    if (end <= start) return {};
    pitch = std::isfinite(pitch) ? pitch : 0.f;
    if (preparedRate != rate) { preparedRate = rate; engine.Init(float(rate)); activeCount=0; }
    const auto& v = settings.values;
    double begin = double(start) * sample.left.size(), finish = double(end) * sample.left.size();
    double span = finish - begin;
    double duration = span / sample.rate;
    bool spawning = allowSpawn && (loop || elapsed < duration);
    hasSource = spawning;
    bool clocked = external && v[GRAIN_SYNC]>.5f;
    if (spawning && (clocked ? clockBeat>=0. && clockBeat+1e-9>=nextClockBeat : countdown<=0.)) {
        int mode = v[GRAIN_SCATTER] > 0.f ? std::clamp(settings.scatterSpeed,0,2) : 0;
        if (mode != scatterMode) { scatterMode = mode; scatterCountdown = 0; }
        bool updateScatter = scatterCountdown == 0;
        if (updateScatter) scatterJitter = random();
        double point = std::min(double(v[GRAIN_POSITION]), .999999999) + scan + (scatterJitter * 2. - 1.) * v[GRAIN_SCATTER] * .5;
        point -= std::floor(point);
        if (int(v[GRAIN_DIRECTION]) == 2 && updateScatter) scatterBackwards = random() < .5f;
        bool backwards = int(v[GRAIN_DIRECTION]) == 2 ? scatterBackwards : int(v[GRAIN_DIRECTION]) == 1 ? !reverse : reverse;
        double grainBegin = begin, grainEnd = finish;
        if (slices && slices->count > 0) {
            int slice = std::clamp(currentSlice, 0, slices->count - 1);
            point = std::min(double(v[GRAIN_POSITION]), .999999999) + scan;
            if (v[GRAIN_SCATTER] > 0.f) {
                if (updateScatter) scatterSlice = random();
                double reach = v[GRAIN_SCATTER] * (slices->count - 1);
                point += slice + (v[GRAIN_POSITION] - .5) * reach + scan * (slices->count - 1) +
                    (backwards ? -1. : 1.) * scatterSlice * reach;
                point -= std::floor(point / slices->count) * slices->count;
                slice = std::min(int(point), slices->count - 1);
            }
            point -= std::floor(point);
            grainBegin = slices->positions[slice] * double(sample.left.size());
            grainEnd = slices->positions[slice + 1] * double(sample.left.size());
        }
        scatterCountdown = updateScatter ? (1 << mode) - 1 : scatterCountdown - 1;
        position = grainBegin + point * (grainEnd - grainBegin);
        if (resetAtBoundary) {
            backwards = reverse;
            if (slices && slices->count > 0) {
                int slice = std::clamp(currentSlice,0,slices->count-1);
                grainBegin = slices->positions[slice] * double(sample.left.size());
                grainEnd = slices->positions[slice + 1] * double(sample.left.size());
            }
            position = reverse ? std::max(grainBegin, grainEnd - 1.) : grainBegin;
            resetAtBoundary = false;
        }
        double speed = playbackSpeed.get(sample.rate, rate, std::clamp(double(pitch), -96., 96.));
        float pan = .5f + v[GRAIN_SPREAD] * (random() - .5f);
        float amplitude = 1.f / std::sqrt(float(activeCount + 1));
        float fractional = onset || clocked ? 0.f : float(std::clamp(-countdown, 0., 1.));
        auto* voice=engine.new_grain();
        voice->start(position, backwards ? -speed : speed, grainBegin, grainEnd,
            std::min((grainEnd - grainBegin) * .25, .001 * sample.rate),
            std::round(v[GRAIN_SIZE]) * float(rate) / 1000.f, v[GRAIN_SHAPE], amplitude, pan, fractional);
        uint8_t slot=uint8_t(voice-grains);
        auto end=activeSlots.begin()+activeCount;
        auto place=std::lower_bound(activeSlots.begin(),end,slot);
        if(place==end||*place!=slot) {
            std::move_backward(place,end,end+1);*place=slot;++activeCount;
        }
        engine.SortGrainList(false);
        double interval=gridBeats[std::clamp(int(v[GRAIN_GRID]),0,int(gridBeats.size())-1)];
        double frequency = v[GRAIN_SYNC] > .5f ? bpm / (60. * interval) : v[GRAIN_DENSITY];
        countdown = std::max(0.,countdown) + rate / std::max(1., frequency) * (v[GRAIN_RANDOM] > .5f && !clocked ? -std::log(std::max(1e-6f, random())) : 1.);
        nextClockBeat=(std::floor((clockBeat+1e-9)/interval)+1.)*interval;
    }
    countdown -= 1.; elapsed += 1. / rate;
    double scanSpan = span;
    if (slices && slices->count > 0 && v[GRAIN_SCATTER] <= 0.f) {
        int slice = std::clamp(currentSlice, 0, slices->count - 1);
        scanSpan = (double(slices->positions[slice + 1]) - slices->positions[slice]) * sample.left.size();
    }
    scan += double(v[GRAIN_SCAN]) * sample.rate / (rate * std::max(1e-12, scanSpan));
    scan -= std::floor(scan);
     std::array<float, 2> output{};
    // Ascending physical slots preserve the original floating-point summation order.
    unsigned remaining=activeCount,i=0;
    while(i<remaining) {
        unsigned index=activeSlots[i];
        auto& grain=grains[index];
        auto frame = grain.tick(sample, tuning);
        output[0] += frame[0]; output[1] += frame[1];
        if (grain.active()) { hasSource = true; ++i; }
        else {
            std::move(activeSlots.begin()+i+1,activeSlots.begin()+remaining,activeSlots.begin()+i);
            --remaining;
        }
    }
    activeCount=remaining;
    engine.Tick();
    if (!spawning && activeCount == 0) active = false;
    return output;
}
}
