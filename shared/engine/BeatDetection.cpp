#include "BeatDetection.hpp"
#include <flucoma/algorithms/util/FFT.hpp>
#include <numeric>
#include <stdexcept>

namespace foundsound {
BeatAnalysis detectBeats(const Sample& sample, const std::function<bool()>& cancelled) {
    auto cancel = [&] { if (cancelled && cancelled()) throw std::runtime_error("Beat detection cancelled"); };
    cancel();
    if (sample.rate <= 0 || sample.left.empty() || (!sample.isMono() && sample.right.size() != sample.left.size()))
        throw std::runtime_error("Assign a sound before detecting beats");
    if (sample.left.size() < size_t(sample.rate / 2)) return {};
    double peak = 0.;
    for (size_t i = 0; i < sample.left.size(); ++i) {
        if (!(i % 65536)) cancel();
        double left = sample.left[i], right = sample.isMono() ? left : sample.right[i];
        if (!std::isfinite(left) || !std::isfinite(right)) throw std::runtime_error("Invalid sample audio");
        peak = std::max({peak, std::abs(left), std::abs(right)});
    }
    if (peak < 1e-8) return {};
    int window = 1024, hop = std::max(1, sample.rate / 200);
    while (window < sample.rate * .04 && window < 8192) window *= 2;
    double frameRate = double(sample.rate) / hop;
    size_t frames = sample.left.size() / hop + 1;
    if (frames > 1000000) throw std::runtime_error("Sample too long for beat detection; use manual BPM");
    constexpr int bands = 64;
    std::array<double, bands + 2> edges{};
    double highest = std::min(12000., sample.rate * .5);
    for (int b = 0; b < bands + 2; ++b)
        edges[b] = (std::pow(1. + highest / 700., double(b) / (bands + 1)) - 1.) * 700.;
    struct Filter { int first = 0; std::vector<double> weights; };
    std::array<Filter, bands> filters;
    for (int b = 0; b < bands; ++b) {
        auto& filter = filters[b];
        filter.first = std::max(1, int(std::ceil(edges[b] * window / sample.rate)));
        int last = std::min(window / 2, int(std::floor(edges[b + 2] * window / sample.rate)));
        for (int bin = filter.first; bin <= last; ++bin) {
            double frequency = double(bin) * sample.rate / window;
            filter.weights.push_back(std::max(0., std::min((frequency - edges[b]) / (edges[b + 1] - edges[b]),
                (edges[b + 2] - frequency) / (edges[b + 2] - edges[b + 1]))) * 2. / (edges[b + 2] - edges[b]));
        }
    }
    fluid::algorithm::FFT fft(window);
    Eigen::ArrayXd input(window), spectrumPower(window / 2 + 1);
    std::vector<double> hann(window), onset(frames), previous(bands, -120.), current(bands);
    for (int j = 0; j < window; ++j) hann[j] = .5 - .5 * std::cos(6.283185307179586 * j / window);
    for (size_t frame = 0; frame < frames; ++frame) {
        cancel();
        spectrumPower.setZero();
        int channels = sample.channels == 1 ? 1 : 2;
        for (int c = 0; c < channels; ++c) {
            const auto& channel = c ? sample.right : sample.left;
            for (int j = 0; j < window; ++j) {
                int64_t p = int64_t(frame * hop) + j - window / 2;
                input[j] = p >= 0 && p < int64_t(channel.size()) ? channel[size_t(p)] * hann[j] / peak : 0.;
            }
            // Power summation preserves attacks in either channel without phase cancellation.
            spectrumPower += fft.process(input).abs2() / (double(window) * window * channels);
        }
        for (int b = 0; b < bands; ++b) {
            const auto& filter = filters[b];
            double power = 1e-12;
            for (size_t j = 0; j < filter.weights.size(); ++j) power += spectrumPower[filter.first + j] * filter.weights[j];
            current[b] = 10. * std::log10(power);
            onset[frame] += std::max(0., current[b] - previous[b]);
        }
        previous.swap(current);
    }
    std::vector<double> prefix(frames + 1);
    std::partial_sum(onset.begin(), onset.end(), prefix.begin() + 1);
    int radius = std::max(1, int(frameRate * .1));
    for (size_t i = 0; i < frames; ++i) {
        size_t first = i > size_t(radius) ? i - radius : 0, last = std::min(frames, i + radius + 1);
        onset[i] = std::max(0., onset[i] - (prefix[last] - prefix[first]) / (last - first));
    }
    double maximum = *std::max_element(onset.begin(), onset.end());
    if (maximum < 1e-7) return {};
    for (auto& value : onset) value /= maximum;
    int peaks = 0;
    for (size_t i = 1; i + 1 < frames; ++i)
        if (onset[i] > .08 && onset[i] > onset[i-1] && onset[i] >= onset[i+1]) ++peaks;
    if (peaks < 3) return {};

    // Short overlapping windows bound FFT memory independently of recording length.
    constexpr int correlationSize = 4096;
    int span = std::min(int(frameRate * 8.), correlationSize / 2);
    int low = std::max(1, int(std::floor(frameRate * 60. / 300.)));
    int high = std::min({int(std::ceil(frameRate * 60. / 20.)), span / 2, int(frames / 3)});
    if (high <= low + 1) return {};
    fluid::algorithm::FFT correlationFFT(correlationSize);
    fluid::algorithm::IFFT correlationIFFT(correlationSize);
    Eigen::ArrayXd block(correlationSize);
    Eigen::ArrayXcd power(correlationSize / 2 + 1);
    std::vector<double> correlation(high + 2, 0.);
    double energy = 0.;
    for (size_t offset = 0; offset < frames; offset += std::max(1, span / 2)) {
        cancel();
        int length = int(std::min(size_t(span), frames - offset));
        if (length <= low * 3) break;
        double mean = std::accumulate(onset.begin() + offset, onset.begin() + offset + length, 0.) / length;
        block.setZero();
        for (int j = 0; j < length; ++j)
            block[j] = (onset[offset + j] - mean) * (.5 - .5 * std::cos(6.283185307179586 * j / (length - 1)));
        power = correlationFFT.process(block).abs2().cast<std::complex<double>>();
        auto values = correlationIFFT.process(power);
        energy += values[0];
        for (int lag = low - 1; lag <= high + 1; ++lag) correlation[lag] += values[lag];
    }
    if (energy <= 1e-12) return {};
    int best = -1;
    double score = 0.;
    for (int lag = low - 1; lag <= high + 1; ++lag) correlation[lag] /= energy;
    for (int lag = low; lag <= high; ++lag) {
        if (correlation[lag] < .15) continue;
        if (correlation[lag] < correlation[lag-1] || correlation[lag] < correlation[lag+1]) continue;
        double octave = std::log2(frameRate * 60. / (lag * 120.));
        double support = lag * 2 <= high ? std::max(0., correlation[lag * 2]) : correlation[lag];
        // Alternating drum timing splits the one-beat peak without moving the two-beat repeat.
        if (lag * 2 <= high)
            for (int at = std::max(low, lag * 2 - std::max(1, lag / 10)); at <= std::min(high, lag * 2 + std::max(1, lag / 10)); ++at)
                support = std::max(support, correlation[at]);
        double candidate = (correlation[lag] + support) * std::exp(-.5 * octave * octave);
        if (candidate > score) { score = candidate; best = lag; }
    }
    if (best <= 0 || correlation[best] < .15) return {};
    double curvature = correlation[best-1] - 2. * correlation[best] + correlation[best+1];
    double period = best + (curvature < -1e-12 ? std::clamp(.5 * (correlation[best-1] - correlation[best+1]) / curvature, -.5, .5) : 0.);

    double mean = std::accumulate(onset.begin(), onset.end(), 0.) / frames, variance = 0.;
    for (double value : onset) variance += (value - mean) * (value - mean);
    double deviation = std::sqrt(variance / std::max(size_t(1), frames - 1));
    if (deviation < 1e-9) return {};
    double sigma = period / 32.;
    int smooth = std::max(1, int(std::ceil(sigma * 3.)));
    std::vector<double> local(frames), cumulative(frames), penalties(size_t(std::ceil(period * 2.)) + 1), kernel(smooth * 2 + 1);
    std::vector<int64_t> back(frames, -1);
    for (int j = -smooth; j <= smooth; ++j) kernel[j + smooth] = std::exp(-.5 * j * j / (sigma * sigma)) / deviation;
    for (size_t i = 0; i < frames; ++i) {
        if (!(i % 1024)) cancel();
        for (int j = -smooth; j <= smooth; ++j) {
            int64_t at = int64_t(i) + j;
            if (at >= 0 && at < int64_t(frames)) local[i] += onset[size_t(at)] * kernel[j + smooth];
        }
    }
    int firstLag = std::max(1, int(std::round(period * .5))), lastLag = int(std::floor(period * 2.));
    for (int lag = firstLag; lag <= lastLag; ++lag) penalties[lag] = 100. * std::pow(std::log(lag / period), 2.);
    size_t tail = 0;
    for (size_t i = 0; i < frames; ++i) {
        if (!(i % 1024)) cancel();
        double prior = 0.;
        for (int lag = firstLag; lag <= lastLag && size_t(lag) <= i; ++lag) {
            double candidate = cumulative[i - lag] - penalties[lag];
            if (candidate > prior) { prior = candidate; back[i] = int64_t(i - lag); }
        }
        cumulative[i] = prior + local[i];
        if (cumulative[i] > cumulative[tail]) tail = i;
    }
    std::vector<size_t> path;
    for (int64_t i = int64_t(tail); i >= 0; i = back[size_t(i)]) path.push_back(size_t(i));
    std::reverse(path.begin(), path.end());
    double threshold = *std::max_element(local.begin(), local.end()) * .1;
    auto first = std::find_if(path.begin(), path.end(), [&](size_t i) { return local[i] >= threshold; });
    auto last = std::find_if(path.rbegin(), path.rend(), [&](size_t i) { return local[i] >= threshold; }).base();
    if (first >= last || last - first < 4) return {};
    int supported = 0;
    for (auto i = first; i != last; ++i) supported += local[*i] >= threshold;
    if (supported < (last - first) * .6) return {};
    BeatAnalysis result;
    for (auto i = first; i != last; ++i) {
        cancel();
        double position = sample.attackStart(double(*i * hop), window / 2);
        double time = std::clamp(double(position) / sample.rate, 0., double(sample.left.size() - 1) / sample.rate);
        if (!result.beats.empty() && time <= result.beats.back()) return {};
        result.beats.push_back(time);
    }
    // Zero padding can create off-grid edge attacks on sustained material.
    double beatSeconds = period / frameRate, edgeSeconds = double(window) / sample.rate;
    if (result.beats.front() < edgeSeconds && std::abs(result.beats[1] - result.beats[0] - beatSeconds) > beatSeconds * .125)
        result.beats.erase(result.beats.begin());
    if (result.beats.back() > double(sample.left.size()) / sample.rate - edgeSeconds &&
            std::abs(result.beats.back() - result.beats[result.beats.size()-2] - beatSeconds) > beatSeconds * .125)
        result.beats.pop_back();
    if (result.beats.size() < 4) return {};
    std::vector<double> intervals;
    for (size_t i = 1; i < result.beats.size(); ++i) intervals.push_back(result.beats[i] - result.beats[i-1]);
    auto middle = intervals.begin() + intervals.size() / 2;
    std::nth_element(intervals.begin(), middle, intervals.end());
    size_t consistent = std::count_if(intervals.begin(), intervals.end(), [&](double interval) {
        return std::abs(interval - *middle) <= *middle * .125;
    });
    if (consistent < intervals.size() * .75) return {};
    // Long baselines prevent alternating attack offsets from biasing the tempo.
    std::vector<double> slopes, offsets;
    size_t stride = std::max(size_t(1), result.beats.size() / 256);
    size_t baseline = std::max(size_t(1), result.beats.size() / 4);
    for (size_t i = 0; i < result.beats.size(); i += stride)
        for (size_t j = i + baseline; j < result.beats.size(); j += stride)
            slopes.push_back((result.beats[j] - result.beats[i]) / (j - i));
    auto slope = slopes.begin() + slopes.size() / 2;
    std::nth_element(slopes.begin(), slope, slopes.end());
    for (size_t i = 0; i < result.beats.size(); ++i)
        offsets.push_back(result.beats[i] - i * *slope);
    auto offset = offsets.begin() + offsets.size() / 2;
    std::nth_element(offsets.begin(), offset, offsets.end());
    result.firstBeat = std::max(0., *offset);
    result.bpm = 60. / *slope;
    if (!std::isfinite(result.bpm) || result.bpm < 20. || result.bpm > 300.) return {};
    cancel();
    return result;
}
}
