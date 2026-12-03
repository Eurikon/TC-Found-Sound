#include "Analysis.hpp"
#include "BeatDetection.hpp"
#include <flucoma/algorithms/public/OnsetDetectionFunctions.hpp>
#include <flucoma/algorithms/public/NoveltySegmentation.hpp>
#include <flucoma/algorithms/public/EnvelopeSegmentation.hpp>
#include <flucoma/algorithms/public/TransientSegmentation.hpp>
#include <stdexcept>

namespace foundsound {
void analyse(Sample& sample, const std::function<bool()>& cancelled) {
    if ((sample.analysis->ready && sample.analysis->beatsReady && sample.analysis->transientsReady) || sample.left.empty() || sample.rate <= 0) return;
    Sample::Analysis result = *sample.analysis;
    bool rebuildAttacks = !result.ready;
    result.sampleFrames = sample.left.size();
    if (!result.beatsReady) {
        result.bpm = result.firstBeat = 0.;
        if (sample.left.size() / std::max(1, sample.rate / 200) + 1 <= 1000000) {
            auto beats = detectBeats(sample, cancelled);
            result.bpm = beats.bpm;
            result.firstBeat = beats.beats.empty() ? 0. : beats.firstBeat * sample.rate / sample.left.size();
        }
        result.beatsReady = true;
    }
    if (cancelled && cancelled()) throw std::runtime_error("Analysis cancelled");
    double peak = 0., leftEnergy = 0., rightEnergy = 0.;
    for (size_t i = 0; i < sample.left.size(); ++i) {
        peak = std::max(peak, double(std::abs(sample.left[i])));
        leftEnergy += double(sample.left[i]) * sample.left[i];
        if (!sample.isMono()) {
            peak = std::max(peak, double(std::abs(sample.right[i])));
            rightEnergy += double(sample.right[i]) * sample.right[i];
        }
        if (!(i % 65536) && cancelled && cancelled()) throw std::runtime_error("Analysis cancelled");
    }
    const auto& channel = rightEnergy > leftEnergy ? sample.right : sample.left;
    if (!result.ready) {
        result.attacks.clear(); result.changes.clear();
        constexpr int bands = 32;
        int window = 1024;
        while (window < sample.rate * .04 && window < 8192) window *= 2;
        std::array<int, bands> bandFirst{}, bandSize{};
        for (int b = 0; b < bands; ++b) {
            int first = std::clamp(int(std::pow(double(window / 2), double(b) / bands)), 1, window / 2);
            int last = std::clamp(int(std::pow(double(window / 2), double(b + 1) / bands)), first + 1, window / 2 + 1);
            bandFirst[b] = first; bandSize[b] = last - first;
        }
        int hop = std::max(1, sample.rate / 200);
        fluid::algorithm::NoveltySegmentation changes(15, bands, 3);
        changes.init(15, 3, bands);
        fluid::algorithm::FFT fft(window);
        Eigen::ArrayXd input(window);
        std::vector<double> mono(window), features(bands);
        fluid::RealVectorView frame(mono.data(), 0, window), spectrum(features.data(), 0, bands);
        double scale = peak > 1e-8 ? 1. / peak : 0.;
        std::vector<double> hann(window);
        for (int j = 0; j < window; ++j) hann[j] = .5 - .5 * std::cos(6.283185307179586 * j / window);
        auto add = [&](std::vector<double>& points, double position) {
            position = std::clamp(position, 0., double(channel.size() - 1));
            if ((points.empty() || position > points.back() + sample.rate * .02) && points.size() < 200000)
                points.push_back(position);
        };
        for (size_t offset = 0; offset < channel.size() + size_t(window); offset += hop * 2) {
            if (cancelled && cancelled()) throw std::runtime_error("Analysis cancelled");
            for (int j = 0; j < window; ++j) {
                int64_t source = int64_t(offset) + j - window / 2;
                mono[j] = source >= 0 && source < int64_t(channel.size()) ? channel[size_t(source)] * scale : 0.;
                input[j] = mono[j] * hann[j];
            }
            auto bins = fft.process(input);
            for (int b = 0; b < bands; ++b) {
                features[b] = std::log1p(bins.segment(bandFirst[b], bandSize[b]).abs().square().mean());
            }
            if (changes.processFrame(spectrum, .05, 12))
                add(result.changes, double(offset) - hop * 20.);
        }
        for (int c = 0; c < (sample.channels == 1 ? 1 : 2); ++c) {
            const auto& audio = c ? sample.right : sample.left;
            fluid::algorithm::OnsetDetectionFunctions attacks(window, 9, fluid::FluidDefaultAllocator());
            attacks.init(window, window, 9);
            std::vector<double> strength(audio.size() / hop + 2), prefix(strength.size() + 1);
            for (size_t i = 0; i < strength.size(); ++i) {
                if (cancelled && cancelled()) throw std::runtime_error("Analysis cancelled");
                for (int j = 0; j < window; ++j) {
                    int64_t source = int64_t(i * hop) + j - window / 2;
                    mono[j] = source >= 0 && source < int64_t(audio.size()) ? audio[size_t(source)] * scale : 0.;
                }
                strength[i] = std::max(0., attacks.processFrame(frame, 2, 9, 0, fluid::FluidDefaultAllocator()));
                prefix[i + 1] = prefix[i] + strength[i];
            }
            double floor = *std::max_element(strength.begin(), strength.end()) * .015;
            size_t radius = std::max(1, sample.rate / (hop * 10));
            for (size_t i = 0; i + 1 < strength.size(); ++i) {
                size_t begin = i > radius ? i - radius : 0, end = std::min(strength.size(), i + radius + 1);
                double threshold = std::max(floor, (prefix[end] - prefix[begin]) / (end - begin) * 1.35);
                if (strength[i] > threshold && (!i || strength[i] > strength[i - 1]) && strength[i] >= strength[i + 1] && result.attacks.size() < 200000)
                    result.attacks.push_back(sample.attackStart(double(i * hop), window / 2, c));
            }
        }
        std::sort(result.attacks.begin(), result.attacks.end());
        size_t count = 0;
        for (double event : result.attacks)
            if (!count || event - result.attacks[count - 1] > sample.rate * .005) result.attacks[count++] = event;
        result.attacks.resize(count);
        result.ready = true;
    }
    if (!result.transientsReady) {
        result.snapAttacks.clear(); result.transients.clear();
        for (int c = 0; c < (sample.channels == 1 ? 1 : 2); ++c) {
            const auto& audio = c ? sample.right : sample.left;
            double channelPeak = 0.;
            for (float value : audio) channelPeak = std::max(channelPeak, double(std::abs(value)));
            if (channelPeak <= 1e-8) continue;
            fluid::algorithm::EnvelopeSegmentation attack;
            attack.init(-80., 0.);
            int fast = std::max(1, sample.rate / 2000), slow = std::max(1, sample.rate / 20);
            int release = std::max(1, sample.rate / 200), tail = std::max(1, sample.rate / 10);
            int separation = std::max(1, sample.rate / 200);
            for (size_t i = 0; i < audio.size(); ++i) {
                if (!(i % 65536) && cancelled && cancelled()) throw std::runtime_error("Analysis cancelled");
                if (attack.processSample(audio[i] / channelPeak, 4., 2., -80., fast, slow, release, tail, 0., separation) && result.snapAttacks.size() < 200000)
                    result.snapAttacks.push_back(sample.nearestZeroCrossing(double(i), 0., double(i), c));
            }
            int order = std::max(20, int(std::round(20. * sample.rate / 48000.)));
            int block = std::max(order + 1, int(std::round(2048. * sample.rate / 48000.)));
            int padding = std::max(order + std::max(1, sample.rate / 48000), int(std::round(512. * sample.rate / 48000.)));
            fluid::algorithm::TransientSegmentation transient(order, block, padding);
            transient.init(order, block, padding);
            transient.setDetectionParameters(1.4, 1.5, 3., std::max(1, sample.rate / 48000), std::max(1, sample.rate / 1920), separation);
            std::vector<double> input(size_t(transient.inputSize())), output(size_t(transient.hopSize()));
            for (size_t offset = 0; offset < audio.size(); offset += output.size()) {
                if (cancelled && cancelled()) throw std::runtime_error("Analysis cancelled");
                for (size_t i = 0; i < input.size(); ++i) input[i] = offset + i < audio.size() ? audio[offset + i] / channelPeak : 0.;
                transient.process(fluid::RealVectorView(input.data(), 0, input.size()), fluid::RealVectorView(output.data(), 0, output.size()));
                // inputSize() includes lookahead; each output frame belongs to this hop's source offset.
                for (size_t i = 0; i < output.size() && offset + i < audio.size(); ++i)
                    if (output[i] && result.transients.size() < 200000)
                        result.transients.push_back(sample.nearestZeroCrossing(double(offset + i), 0., double(offset + i), c));
            }
        }
        for (auto* events : {&result.snapAttacks, &result.transients}) {
            std::sort(events->begin(), events->end());
            size_t count = 0;
            for (double event : *events)
                if (!count || event - (*events)[count - 1] > sample.rate * .001) (*events)[count++] = event;
            events->resize(count);
        }
        result.transientsReady = true;
    }
    if (rebuildAttacks) {
        for (double event : result.transients) {
            if (cancelled && cancelled()) throw std::runtime_error("Analysis cancelled");
            if (result.attacks.size() >= 200000) break;
            result.attacks.push_back(sample.attackStart(event, std::max(1, sample.rate / 40)));
        }
        std::sort(result.attacks.begin(), result.attacks.end());
        size_t count = 0;
        for (double event : result.attacks)
            if (!count || event - result.attacks[count - 1] > sample.rate * .005) result.attacks[count++] = event;
        result.attacks.resize(count);
    }
    sample.analysis = std::make_shared<const Sample::Analysis>(std::move(result));
}
}
