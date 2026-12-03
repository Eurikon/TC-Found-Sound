#include "SampleStorage.hpp"
#include <filesystem>
#include <fstream>
#include <random>
#include <sstream>
#include <stdexcept>
#include <set>

namespace foundsound {
namespace fs = std::filesystem;
namespace {
void copyAudio(const std::string& source, const std::string& target, const std::function<bool()>& cancelled, bool allowHardLink = true) {
    if (!fs::is_regular_file(source)) throw std::runtime_error("Sample audio file missing");
    if (fs::file_size(source) > 128 * 1024 * 1024) throw std::runtime_error("Sample audio file too large");
    if (cancelled && cancelled()) throw std::runtime_error("Load cancelled");
    if (fs::exists(target)) {
        if (fs::equivalent(source, target)) return;
        std::ifstream a(source, std::ios::binary), b(target, std::ios::binary);
        if (fs::file_size(source) != fs::file_size(target)) throw std::runtime_error("Sample audio identity conflict");
        std::array<char, 65536> x{}, y{};
        while (a.read(x.data(), x.size()) || a.gcount()) {
            b.read(y.data(), a.gcount());
            if (b.gcount() != a.gcount() || !std::equal(x.begin(), x.begin() + a.gcount(), y.begin()))
                throw std::runtime_error("Sample audio identity conflict");
            if (cancelled && cancelled()) throw std::runtime_error("Load cancelled");
        }
        if (!a.eof()) throw std::runtime_error("Could not read sample audio");
        return;
    }
    std::string temporary = target + "." + newFileId() + ".part";
    try {
        std::error_code error;
        if (allowHardLink) fs::create_hard_link(source, temporary, error);
        if (!allowHardLink || error) {
            std::ifstream input(source, std::ios::binary);
            std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
            if (!input || !output) throw std::runtime_error("Could not store sample audio");
            std::array<char, 65536> buffer{};
            size_t copied = 0;
            while (input.read(buffer.data(), buffer.size()) || input.gcount()) {
                copied += size_t(input.gcount());
                if (copied > 128 * 1024 * 1024) throw std::runtime_error("Audio file too large");
                output.write(buffer.data(), input.gcount());
                if (!output) throw std::runtime_error("Could not store sample audio");
                if (cancelled && cancelled()) throw std::runtime_error("Load cancelled");
            }
            output.close();
            if (!input.eof() || !output) throw std::runtime_error("Could not store sample audio");
        }
        if (cancelled && cancelled()) throw std::runtime_error("Load cancelled");
        fs::rename(temporary, target);
    } catch (...) { std::error_code error; fs::remove(temporary, error); throw; }
}
}
std::string newFileId() {
    std::random_device random;
    std::ostringstream text;
    text << std::hex << (uint64_t(random()) << 32 | random());
    return text.str();
}
bool validFingerprint(const std::string& value) {
    return !value.empty() && value.size() <= 16 && std::all_of(value.begin(), value.end(), [](char c) {
        return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
    });
}
std::shared_ptr<const Sample::Analysis> readAnalysis(const std::string& path, const std::string& fingerprint, size_t frames) {
    std::error_code error;
    if (!fs::is_regular_file(path,error) || fs::file_size(path,error)>16*1024*1024 || error) return {};
    std::unique_ptr<json_t,decltype(&json_decref)> root(json_load_file(path.c_str(),JSON_REJECT_DUPLICATES,nullptr),&json_decref);
    const char* identity=json_string_value(json_object_get(root.get(),"fingerprint"));
    auto version=json_integer_value(json_object_get(root.get(),"version"));
    if (!identity || fingerprint!=identity || version!=6) return {};
    auto result=std::make_shared<Sample::Analysis>();
    result->sampleFrames=frames;
    {
        json_t* count=json_object_get(root.get(),"frames");
        json_t* bpm=json_object_get(root.get(),"bpm");
        json_t* first=json_object_get(root.get(),"firstBeat");
        if (!json_is_integer(count) || json_integer_value(count)<=0 || uint64_t(json_integer_value(count))!=frames ||
                !json_is_number(bpm) || !json_is_number(first)) return {};
        result->bpm=json_number_value(bpm); result->firstBeat=json_number_value(first);
        if (!std::isfinite(result->bpm) || (result->bpm!=0. && (result->bpm<20. || result->bpm>300.)) ||
                !std::isfinite(result->firstBeat) || result->firstBeat<0. || result->firstBeat>=1. ||
                (result->bpm==0. && result->firstBeat!=0.)) return {};
        result->beatsReady=true;
    }
    for (int channel=0;channel<4;++channel) {
        auto& points=channel==3?result->snapAttacks:channel==2?result->transients:channel?result->changes:result->attacks;
        json_t* values=json_object_get(root.get(),channel==3?"snapAttacks":channel==2?"transients":channel?"changes":"attacks");
        if(!json_is_array(values) || json_array_size(values)>200000) return {};
        size_t i;json_t* value;
        json_array_foreach(values,i,value) {
            double point=json_number_value(value);
            if(!json_is_number(value)||!std::isfinite(point)||point<0.||point>=frames||(!points.empty()&&point<=points.back())) return {};
            points.push_back(point);
        }
    }
    result->transientsReady=true;
    result->ready=true;return result;
}
std::shared_ptr<CachedFile> cacheAudioFile(const std::string& source, const std::string& directory,
        const std::function<bool()>& cancelled, const std::string& expectedFingerprint, bool allowHardLink) {
    fs::create_directories(directory);
    auto cached = std::make_shared<CachedFile>((fs::path(directory) / (newFileId() + ".audio")).string());
    copyAudio(source, cached->path, cancelled, allowHardLink);
    if (!expectedFingerprint.empty()) {
        std::ifstream input(cached->path, std::ios::binary);
        std::array<char, 65536> buffer{};
        uint64_t hash = 14695981039346656037ull;
        while (input.read(buffer.data(), buffer.size()) || input.gcount()) {
            for (std::streamsize i = 0; i < input.gcount(); ++i) {
                hash ^= static_cast<unsigned char>(buffer[i]); hash *= 1099511628211ull;
            }
            if (cancelled && cancelled()) throw std::runtime_error("Load cancelled");
        }
        if (!input.eof()) throw std::runtime_error("Could not read sample audio");
        std::ostringstream fingerprint; fingerprint << std::hex << hash;
        if (fingerprint.str() != expectedFingerprint)
            throw std::runtime_error("Saved sample identity does not match file");
    }
    return cached;
}
}

namespace foundsound {
void savePatchSample(const std::string& directory, const SampleFile& file, bool embedLocal) {
    fs::create_directories(directory);
    if (!file.sound.present() || (file.sound.local && !embedLocal && !file.sound.localPath.empty())) {
        for (const auto& item : fs::directory_iterator(directory)) {
            auto name = item.path().filename().string();
            if (name.rfind("sample-",0) == 0 && item.is_regular_file()) fs::remove(item.path());
        }
        return;
    }
    if (!validFingerprint(file.fingerprint)) throw std::runtime_error("Invalid sample identity");
    std::string target = (fs::path(directory) / ("sample-" + file.fingerprint + ".audio")).string();
    copyAudio(file.path, target, {}, false);
    if (file.analysis && file.analysis->ready && file.analysis->beatsReady && file.analysis->transientsReady) {
        auto cached = readAnalysis(target + ".analysis.json", file.fingerprint, file.analysis->sampleFrames);
        if (!cached) {
            std::unique_ptr<json_t, decltype(&json_decref)> root(json_object(), &json_decref);
            json_object_set_new(root.get(), "version", json_integer(6));
            json_object_set_new(root.get(), "fingerprint", json_string(file.fingerprint.c_str()));
            json_object_set_new(root.get(), "frames", json_integer(file.analysis->sampleFrames));
            json_object_set_new(root.get(), "bpm", json_real(file.analysis->bpm));
            json_object_set_new(root.get(), "firstBeat", json_real(file.analysis->firstBeat));
            for (int channel = 0; channel < 4; ++channel) {
                json_t* points = json_array();
                for (double point : channel == 3 ? file.analysis->snapAttacks : channel == 2 ? file.analysis->transients : channel ? file.analysis->changes : file.analysis->attacks)
                    json_array_append_new(points, json_real(point));
                json_object_set_new(root.get(), channel == 3 ? "snapAttacks" : channel == 2 ? "transients" : channel ? "changes" : "attacks", points);
            }
            std::string temporary = target + ".analysis.part";
            if (json_dump_file(root.get(), temporary.c_str(), JSON_COMPACT) != 0) {
                std::remove(temporary.c_str()); throw std::runtime_error("Could not save sample analysis");
            }
            fs::rename(temporary, target + ".analysis.json");
        }
    }
    for (const auto& item : fs::directory_iterator(directory)) {
        std::string name = item.path().filename().string();
        if (item.path().string() == target || item.path().string() == target + ".analysis.json") continue;
        if (name.rfind("sample-", 0) == 0 && item.is_regular_file()) fs::remove(item.path());
    }
}
}
