#include "Audio.hpp"
#include <fstream>
#include <stdexcept>
#include <sstream>
#define STB_VORBIS_NO_STDIO
#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wtautological-compare"
#endif
#include "../../dep/stb/stb_vorbis.c"
#if defined(__clang__)
#pragma clang diagnostic pop
#endif
#define DR_WAV_IMPLEMENTATION
#include "../../dep/dr_libs/dr_wav.h"
#define DR_MP3_IMPLEMENTATION
#include "../../dep/dr_libs/dr_mp3.h"
#define DR_FLAC_IMPLEMENTATION
#include "../../dep/dr_libs/dr_flac.h"

namespace foundsound {
CachedFile::~CachedFile() { if (!path.empty()) std::remove(path.c_str()); }
double Sample::attackStart(double position, int radius, int channel) const {
    if (left.empty() || (!isMono() && right.size() != left.size()) || rate <= 0 || !std::isfinite(position)) return position;
    position = std::clamp(position, 0., double(left.size() - 1)); radius = std::max(0, radius);
    auto energy = [&](int64_t i) {
        if (i < 0 || i >= int64_t(left.size())) return 0.;
        if (isMono()) { double v = left[size_t(i)]; return channel >= 0 ? v * v : 2. * v * v; }
        if (channel >= 0) { double v = channel ? right[size_t(i)] : left[size_t(i)]; return v * v; }
        return double(left[size_t(i)]) * left[size_t(i)] + double(right[size_t(i)]) * right[size_t(i)];
    };
    int width = std::max(1, rate / 500);
    int64_t begin = std::max<int64_t>(0, int64_t(position) - radius);
    int64_t end = std::min<int64_t>(left.size() - 1, int64_t(position) + radius);
    double before = 0., after = 0., maximum = 0., peak = 0.;
    int64_t best = begin;
    for (int j = 0; j < width; ++j) { before += energy(begin - width + j); after += energy(begin + j); }
    for (int64_t i = begin; i <= end; ++i) {
        peak = std::max(peak, after);
        if (after - before > maximum) { maximum = after - before; best = i; }
        before += energy(i) - energy(i - width); after += energy(i + width) - energy(i);
    }
    if (maximum <= std::max(1e-16, peak * .15)) return std::clamp(position, 0., double(left.size() - 1));
    before = after = 0.;
    for (int j = 0; j < width; ++j) { before += energy(best - width + j); after += energy(best + j); }
    // Locate the leading edge above the local background, not the drum's peak.
    int64_t first = std::max(begin, best - rate / 50), minimumAt = best;
    double minimum = after, strongest = after, current = after;
    for (int64_t i = best; i > first; --i) {
        current += energy(i - 1) - energy(i + width - 1);
        if (current < minimum) { minimum = current; minimumAt = i - 1; }
    }
    double threshold = minimum + (strongest - minimum) * .05;
    current = minimum;
    for (int64_t i = minimumAt; i < best; ++i) {
        if (current >= threshold) return double(i);
        current += energy(i + width) - energy(i);
    }
    return double(best);
}
double Sample::nearestZeroCrossing(double position, double lower, double upper, int channel) const {
    if (left.size() < 2 || (!isMono() && right.size() != left.size()) || rate <= 0 || !std::isfinite(position) ||
            !std::isfinite(lower) || !std::isfinite(upper) || lower > upper) return position;
    lower = std::clamp(lower, 0., double(left.size())); upper = std::clamp(upper, lower, double(left.size()));
    position = std::clamp(position, lower, upper);
    if (position == 0. || position == left.size()) return position;
    double first = std::max(lower, position - rate * .005), last = std::min(upper, position + rate * .005);
    size_t begin = size_t(std::floor(first)), end = std::min(left.size() - 1, size_t(std::ceil(last)));
    double leftEnergy = 0., rightEnergy = 0.;
    if (channel < 0 && !isMono())
        for (size_t i = begin; i <= end; ++i) { leftEnergy += std::abs(left[i]); rightEnergy += std::abs(right[i]); }
    // Avoid cancellation in anti-phase stereo and ignore a silent channel when choosing crossings.
    const auto& audio = !isMono() && (channel == 1 || (channel < 0 && rightEnergy > leftEnergy)) ? right : left;
    double nearest = position, distance = last - first + 1.;
    for (size_t i = begin; i < end; ++i) {
        if ((audio[i] < 0.f && audio[i + 1] < 0.f) || (audio[i] > 0.f && audio[i + 1] > 0.f)) continue;
        double crossing = audio[i] == audio[i + 1] ? std::clamp(position, double(i), double(i + 1)) :
            i + double(audio[i]) / (double(audio[i]) - audio[i + 1]);
        if (crossing < first || crossing > last) continue;
        double nextDistance = std::abs(crossing - position);
        if (nextDistance < distance) { nearest = crossing; distance = nextDistance; }
    }
    return nearest;
}
double Sample::nextEventCrossing(double position, double lower, double upper, bool transient, int direction) const {
    if (left.empty() || rate <= 0 || !std::isfinite(position) || !std::isfinite(lower) ||
            !std::isfinite(upper) || lower > upper || !direction) return position;
    lower = std::clamp(lower, 0., double(left.size())); upper = std::clamp(upper, lower, double(left.size()));
    position = std::clamp(position, lower, upper);
    const auto& points = transient ? analysis->transients : analysis->snapAttacks;
    if (points.empty()) return position;
    double tolerance = std::max(1e-5, double(left.size()) * 2. * 1.1920928955078125e-7);
    if (direction > 0) {
        auto next = std::upper_bound(points.begin(), points.end(), position + tolerance);
        if (next != points.end() && *next <= upper) return std::max(lower, *next);
        return upper;
    }
    auto next = std::lower_bound(points.begin(), points.end(), position - tolerance);
    if (next != points.begin() && *std::prev(next) >= lower) return std::min(upper, *std::prev(next));
    return lower;
}
std::shared_ptr<Sample> decode(const std::string& path, const Sound& sound, bool original,
        size_t memoryBudget, const std::function<bool()>& cancelled) {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) throw std::runtime_error("Cannot open sample file");
    const auto bytes = file.tellg();
    if (bytes <= 0 || bytes > 128 * 1024 * 1024) throw std::runtime_error("File must be smaller than 128 MB");
    if (size_t(bytes) > memoryBudget) throw std::runtime_error("Sample memory limit reached");
    if (cancelled && cancelled()) throw std::runtime_error("Load cancelled");
    file.seekg(0);
    std::vector<uint8_t> encoded(static_cast<size_t>(bytes));
    if (!file.read(reinterpret_cast<char*>(encoded.data()), bytes)) throw std::runtime_error("Cannot read sample file");
    drwav wav{}; drmp3 mp3{}; drflac* flac = nullptr; stb_vorbis* ogg = nullptr;
    enum { WAV, MP3, FLAC, OGG } kind;
    const char* fileType;
    uint64_t frames = 0;
    unsigned channels = 0, rate = 0;
    if (drwav_init_memory(&wav, encoded.data(), encoded.size(), nullptr)) {
        kind = WAV; frames = wav.totalPCMFrameCount; channels = wav.channels; rate = wav.sampleRate;
        fileType = wav.container == drwav_container_aiff ? "AIFF" : wav.container == drwav_container_w64 ? "W64" : "WAV";
    } else if ((flac = drflac_open_memory(encoded.data(), encoded.size(), nullptr))) {
        kind = FLAC; frames = flac->totalPCMFrameCount; channels = flac->channels; rate = flac->sampleRate;
        fileType = flac->container == drflac_container_ogg ? "OGG" : "FLAC";
    } else if (encoded.size() >= 4 && std::equal(encoded.begin(), encoded.begin() + 4, "OggS") &&
            (ogg = stb_vorbis_open_memory(encoded.data(), int(encoded.size()), nullptr, nullptr))) {
        kind = OGG; frames = stb_vorbis_stream_length_in_samples(ogg);
        auto info = stb_vorbis_get_info(ogg); channels = unsigned(info.channels); rate = info.sample_rate;
        fileType = "OGG";
    } else if (drmp3_init_memory(&mp3, encoded.data(), encoded.size(), nullptr)) {
        kind = MP3; frames = drmp3_get_pcm_frame_count(&mp3); channels = mp3.channels; rate = mp3.sampleRate;
        fileType = "MP3";
    } else throw std::runtime_error("Unsupported audio format");
    auto close = [&] { if (kind == WAV) drwav_uninit(&wav); else if (kind == MP3) drmp3_uninit(&mp3); else if (kind == FLAC) drflac_close(flac); else stb_vorbis_close(ogg); };
    if (!rate || rate > 384000 || (!frames && kind != FLAC) || channels < 1 || channels > 2 || frames > 24000000) {
        close(); throw std::runtime_error("Use mono/stereo audio up to 24 million frames");
    }
    std::shared_ptr<Sample> sample;
    uint64_t read = 0;
    try {
        size_t blockFrames = frames ? size_t(std::min<uint64_t>(frames,4096)) : 4096;
        size_t scratchBytes = blockFrames * channels * sizeof(float);
        auto required = [&](size_t left, size_t right, uint64_t count) {
            return size_t(bytes) + scratchBytes + (left + right + ((count + 255) / 256) * channels) * sizeof(float);
        };
        if (required(size_t(frames),channels == 2 ? size_t(frames) : 0,frames) > memoryBudget)
            throw std::runtime_error("Sample memory limit reached");
        std::vector<float> block(blockFrames * channels);
        scratchBytes = block.capacity() * sizeof(float);
        sample = std::make_shared<Sample>();
        sample->channels = int(channels);
        sample->left.resize(size_t(frames));
        if (channels == 2) sample->right.resize(size_t(frames));
        while (!frames || read < frames) {
            if (cancelled && cancelled()) throw std::runtime_error("Load cancelled");
            uint64_t wanted = frames ? std::min<uint64_t>(blockFrames,frames-read) : blockFrames;
            uint64_t got = kind == WAV ? drwav_read_pcm_frames_f32(&wav,wanted,block.data()) :
                kind == MP3 ? drmp3_read_pcm_frames_f32(&mp3,wanted,block.data()) :
                kind == FLAC ? drflac_read_pcm_frames_f32(flac,wanted,block.data()) :
                uint64_t(stb_vorbis_get_samples_float_interleaved(ogg,int(channels),block.data(),int(wanted*channels)));
            if (!got) break;
            if (got > wanted || read + got > 24000000) throw std::runtime_error("Sample exceeds 24 million frames");
            if (read + got > sample->left.capacity() || (channels == 2 && read + got > sample->right.capacity())) {
                size_t previous = std::max(sample->left.capacity(),sample->right.capacity());
                size_t capacity = std::max(size_t(read+got),std::min(size_t(24000000),previous*2));
                if (required(capacity,channels == 2 ? capacity : 0,read+got) + previous*sizeof(float) > memoryBudget) capacity = size_t(read+got);
                if (required(capacity,channels == 2 ? capacity : 0,read+got) + previous*sizeof(float) > memoryBudget)
                    throw std::runtime_error("Sample memory limit reached");
                sample->left.reserve(capacity);
                if (channels == 2) sample->right.reserve(capacity);
            }
            if (required(sample->left.capacity(),sample->right.capacity(),read+got) > memoryBudget)
                throw std::runtime_error("Sample memory limit reached");
            if (!frames) { sample->left.resize(size_t(read+got)); if (channels == 2) sample->right.resize(size_t(read+got)); }
            for (size_t i = 0; i < got; ++i) {
                float l = block[i*channels];
                sample->left[size_t(read)+i] = std::isfinite(l) ? l : 0.f;
                if (channels == 2) { float r = block[i*channels+1]; sample->right[size_t(read)+i] = std::isfinite(r) ? r : 0.f; }
            }
            read += got;
        }
        sample->left.resize(size_t(read)); if (channels == 2) sample->right.resize(size_t(read));
    } catch (...) { close(); throw; }
    close();
    if (cancelled && cancelled()) throw std::runtime_error("Load cancelled");
    if (!read) throw std::runtime_error("Audio contains no decodable frames");
    if (size_t(bytes) + (sample->left.capacity() + sample->right.capacity() + ((read + 255) / 256) * channels) * sizeof(float) > memoryBudget)
        throw std::runtime_error("Sample memory limit reached");
    uint64_t hash = 14695981039346656037ull;
    for (uint8_t byte : encoded) { hash ^= byte; hash *= 1099511628211ull; }
    std::ostringstream fingerprint; fingerprint << std::hex << hash;
    sample->fingerprint = fingerprint.str();
    sample->sound = sound; sample->path = path; sample->rate = int(rate); sample->original = original;
    sample->channels = int(channels); sample->fileType = fileType;
    sample->sound.duration = double(read) / rate;
    for (unsigned channel = 0; channel < channels; ++channel) sample->peakBlocks[channel].resize((read + 255) / 256);
    for (size_t i = 0; i < read; ++i) {
        if (!(i & 4095) && cancelled && cancelled()) throw std::runtime_error("Load cancelled");
        size_t bin = std::min<size_t>(159, i * 160 / read);
        for (unsigned channel = 0; channel < channels; ++channel) {
            float value = std::abs(channel ? sample->right[i] : sample->left[i]);
            sample->peaks[channel][bin] = std::max(sample->peaks[channel][bin], value);
            sample->peakBlocks[channel][i / 256] = std::max(sample->peakBlocks[channel][i / 256], value);
        }
    }
    for (const auto& channel : sample->peaks) for (float peak : channel) {
        sample->waveformScale = std::min(sample->waveformScale, 1. / std::max(1., double(peak)));
    }
    return sample;
}
}
