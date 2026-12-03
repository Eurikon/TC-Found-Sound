#pragma once
#include "Audio.hpp"

namespace foundsound {
struct BeatAnalysis {
    std::vector<double> beats;
    double bpm = 0.;
    double firstBeat = 0.;
};
BeatAnalysis detectBeats(const Sample& sample, const std::function<bool()>& cancelled = {});
}
