#pragma once
#include "PlaybackSettings.hpp"
#include <jansson.h>

namespace foundsound {
json_t* soundJson(const Sound& sound);
Sound parseSound(json_t* object);
std::string newFileId();
bool validFingerprint(const std::string& value);
std::shared_ptr<const Sample::Analysis> readAnalysis(const std::string& path, const std::string& fingerprint, size_t frames);
std::shared_ptr<CachedFile> cacheAudioFile(const std::string& source, const std::string& directory,
    const std::function<bool()>& cancelled = {}, const std::string& expectedFingerprint = "", bool allowHardLink = true);
struct SampleFile {
    Sound sound;
    std::string fingerprint, path;
    bool original = true;
    std::shared_ptr<CachedFile> cachedFile;
    PerformanceSettings performance;
    std::shared_ptr<const Sample::Analysis> analysis;
};
void savePatchSample(const std::string& directory, const SampleFile& file, bool embedLocal = true);
}
