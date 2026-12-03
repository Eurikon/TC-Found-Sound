#pragma once
#include <array>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>
#include <functional>

namespace foundsound {
struct OutputLimiter {
    std::array<std::array<float, 2>, 1024> delay{};
    int frames = 1, cursor = 0, hold = 0;
    float peak = 0.f, gain = 1.f, attack = 1.f, release = 0.f;
    void prepare(double rate) {
        rate = std::isfinite(rate) && rate > 0. ? rate : 48000.;
        frames = int(std::clamp(std::round(rate * .001), 1., 1024.));
        attack = float(1. - std::exp(-8. / frames));
        release = float(std::exp(-1. / (.05 * rate)));
        delay = {}; cursor = hold = 0; peak = 0.f; gain = 1.f;
    }
    std::array<float, 2> tick(std::array<float, 2> input) {
        constexpr float bound = 1.f;
        for (auto& value : input) if (!std::isfinite(value)) value = 0.f;
        float level = std::max(std::abs(input[0]), std::abs(input[1]));
        if (level >= peak) { peak = level; hold = frames; }
        else if (hold > 0) --hold;
        else peak *= release;
        float target = peak > bound ? bound / peak : 1.f;
        gain += (target-gain) * (target < gain ? attack : 1.f-release);
        auto output = delay[cursor]; delay[cursor] = input;
        cursor = (cursor + 1) % frames;
        float outputPeak = std::max(std::abs(output[0]),std::abs(output[1]));
        // Bound the delayed peak even while the attack envelope is converging.
        if (outputPeak > bound) gain = std::min(gain, bound/outputPeak);
        for (auto& value : output) value *= gain;
        return output;
    }
};
struct Sound {
    int64_t id = 0;
    std::string name, author, license, source, preview, localPath;
    double duration = 0.;
    bool local = false;
    bool present() const { return local || id > 0; }
};
struct CachedFile {
    std::string path;
    explicit CachedFile(std::string path) : path(std::move(path)) {}
    ~CachedFile();
};
struct Sample {
    struct Analysis {
        std::vector<double> attacks, changes, transients, snapAttacks;
        bool ready = false;
        bool beatsReady = false;
        bool transientsReady = false;
        double bpm = 0., firstBeat = 0.;
        size_t sampleFrames = 0;
    };
    inline static const std::shared_ptr<const Analysis> emptyAnalysis = std::make_shared<const Analysis>();
    std::shared_ptr<const Analysis> analysis = emptyAnalysis;
    Sound sound;
    std::string path, fingerprint, fileType;
    int rate = 0, channels = 0;
    bool original = false;
    double waveformScale = 1.;
    std::vector<float> left, right;
    std::array<std::array<float, 160>, 2> peaks{};
    std::array<std::vector<float>, 2> peakBlocks;
    std::shared_ptr<CachedFile> cachedFile;
    bool isMono() const { return channels == 1; }
    bool sameSound(const Sample& other) const {
        return sound.local == other.sound.local && (sound.local ? fingerprint == other.fingerprint : sound.id == other.sound.id);
    }
    double nearestZeroCrossing(double position, double lower, double upper, int channel = -1) const;
    double attackStart(double position, int radius, int channel = -1) const;
    double nextEventCrossing(double position, double lower, double upper, bool transient, int direction) const;
    float valueAt(int channel, double position, bool cubic = false, size_t lower = 0, size_t upper = 0) const {
        const auto& audio = channel && !isMono() ? right : left;
        if (audio.empty()) return 0.f;
        upper=upper?std::min(upper,audio.size()):audio.size();
        if(lower>=upper)return 0.f;
        position = std::clamp(position, double(lower), double(upper - 1));
        size_t a = size_t(position), b = std::min(a + 1, upper - 1);
        float t = float(position - a);
        if (t == 0.f) return audio[a];
        if (!cubic) return audio[a] + (audio[b] - audio[a]) * t;
        float p0 = audio[a > lower ? a - 1 : lower], p1 = audio[a], p2 = audio[b], p3 = audio[std::min(a + 2, upper - 1)];
        return p1 + .5f * t * (p2 - p0 + t * (2.f * p0 - 5.f * p1 + 4.f * p2 - p3 +
            t * (3.f * (p1 - p2) + p3 - p0)));
    }
    std::array<float,2> frameAt(double position, bool cubic = false, size_t lower = 0, size_t upper = 0) const {
        if(isMono()) { float value=valueAt(0,position,cubic,lower,upper);return {value,value}; }
        if(left.empty()||left.size()!=right.size())return {valueAt(0,position,cubic,lower,upper),valueAt(1,position,cubic,lower,upper)};
        upper=upper?std::min(upper,left.size()):left.size();
        if(lower>=upper)return {};
        position=std::clamp(position,double(lower),double(upper-1));
        size_t a=size_t(position),b=std::min(a+1,upper-1);
        float t=float(position-a);
        if(t==0.f)return {left[a],right[a]};
        std::array<float,2> result;
        for(int channel=0;channel<2;++channel) {
            const auto& audio=channel?right:left;
            if(!cubic)result[channel]=audio[a]+(audio[b]-audio[a])*t;
            else {
                float p0=audio[a>lower?a-1:lower],p1=audio[a],p2=audio[b],p3=audio[std::min(a+2,upper-1)];
                result[channel]=p1+.5f*t*(p2-p0+t*(2.f*p0-5.f*p1+4.f*p2-p3+t*(3.f*(p1-p2)+p3-p0)));
            }
        }
        return result;
    }
    float waveformPeak(int channel, size_t begin, size_t end) const {
        if (channel < 0 || channel > 1) return 0.f;
        if (isMono()) channel = 0;
        const auto& audio = channel ? right : left;
        end = std::min(end, audio.size());
        float peak = 0.f;
        while (begin < end) {
            if (!(begin % 256) && end - begin >= 256 && begin / 256 < peakBlocks[channel].size()) {
                float value = peakBlocks[channel][begin / 256];
                peak = std::max(peak, value);
                begin += 256;
            } else {
                float value = std::abs(audio[begin]);
                peak = std::max(peak, value);
                ++begin;
            }
        }
        return peak;
    }
};
std::shared_ptr<Sample> decode(const std::string& path, const Sound& sound, bool original,
    size_t memoryBudget = 768 * 1024 * 1024, const std::function<bool()>& cancelled = {});

}
