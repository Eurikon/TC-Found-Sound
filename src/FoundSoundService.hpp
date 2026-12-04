#pragma once
#include "SampleStorage.hpp"
#include "FreesoundAuth.hpp"
#include <array>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>

namespace foundsound {
std::string licenseName(const std::string& url);
bool trustedUrl(const std::string& url, bool apiOnly = false);
struct SampleEdit { SampleFile before, after; };
struct View {
    std::vector<Sound> results;
    std::shared_ptr<Sample> preview, sample;
    SampleFile file;
    unsigned performanceVersion = 0;
    std::string status, error, accountStatus = "Enter your personal Freesound credentials", clientId;
    bool busy = false, connected = false, authorized = false, showingAssigned = true;
    uint64_t downloadId = 0, downloadReceived = 0, downloadTotal = 0;
    bool downloading = false, downloadComplete = false, downloadOriginal = false;
    bool loadingLocal = false, assigning = false, pendingLocal = false;
    int page = 1;
    int64_t totalResults = 0;
    int64_t pageCount() const { return totalResults / 5 + (totalResults % 5 != 0); }
    bool next = false;
    bool previewPrevious = false, previewNext = false;
    std::shared_ptr<Sample> displayed() const { return showingAssigned ? sample : preview; }
};
class Service {
    struct Task { std::function<void()> run; uint64_t selection = 0; bool account = false; uint64_t search = 0; };
    std::mutex mutex;
    std::condition_variable wake;
    bool cleanupRequested = false;
    std::deque<Task> tasks;
    std::deque<SampleEdit> edits;
    std::thread worker;
    View state;
    // Invalidated under mutex whenever state or preview navigation changes.
    std::shared_ptr<const View> cachedView;
    int viewMaxMinutes = 0;
    bool viewExclude = false;
    std::string cache, caFile, settingsFile, key, client, access, refresh;
    FreesoundAuth authorization;
    std::vector<std::shared_ptr<Sample>> retained;
    int64_t tokenExpires = 0;
    std::atomic<bool> stopping{false};
    std::atomic<uint64_t> selectionGeneration{0};
    std::atomic<uint64_t> searchGeneration{0};
    std::string searchQuery;
    int searchFilter = 0, searchMaxMinutes = 1;
    bool searchExclude = false, searchReusable = false;
    std::vector<Sound> previewResults;
    int previewPage = 1, previewIndex = -1;
    bool previewHasNext = false, previewAtStart = false, previewAtEnd = false;
    uint64_t activeSelection = 0, activeSearch = 0;
    void run();
    void submit(std::function<void()> fn, uint64_t selection = 0, bool account = false, uint64_t search = 0);
    uint64_t nextSelection();
    bool cancelled() const;
    void status(const std::string& value, bool account = false);
    void keep(const std::shared_ptr<Sample>& sample);
    bool collect();
    size_t memoryAvailable();
    std::vector<uint8_t> request(const std::string& url, const std::string& authorization,
        const std::string& post = "", bool audio = false, double audioDuration = 0.);
    std::string savedCredentials();
    void refreshAccess();
    std::shared_ptr<Sample> download(const Sound& sound, bool original);
    std::shared_ptr<Sample> loadEntry(SampleFile& entry);
    void commitSample(SampleFile file, std::shared_ptr<Sample> sample, bool edit);
    std::shared_ptr<const View> viewLocked();
public:
    std::atomic<int> maxFileMinutes{1};
    std::atomic<bool> filterOverDuration{false};
    bool canDownload(const Sound& sound) const {
        return sound.local || (std::isfinite(sound.duration) && sound.duration > 0. && sound.duration <= maxFileMinutes.load() * 60.);
    }
    std::atomic<const Sample*> selected{nullptr}, assigned{nullptr};
    // The worker checks both audio readers before releasing a retired sample.
    std::array<std::atomic<const Sample*>, 2> hazards{};
    Service(std::string cachePath, std::string caPath, std::string settingsPath);
    ~Service();
    std::shared_ptr<const View> view();
    bool takeEdit(SampleEdit& edit);
    void setCredentials(std::string apiKey, std::string clientId);
    void forgetCredentials();
    void beginAuthorization();
    void authorize(const std::string& response);
    void search(const std::string& query, int filter, int page = 1, int previewDirection = 0);
    bool canReuseSearch(const std::string& query, int filter);
    void navigatePreview(int direction);
    void select(const Sound& sound);
    void selectLocal(const std::string& path);
    void showAssigned();
    void cancelSelection();
    void restoreSample(SampleFile entry, bool edit = false);
    void assignSelected();
    void useDetectedTempo();
    void clearSample(bool edit = true);
    void report(const std::string& message);
    void updatePerformance(const std::string& fingerprint, const PerformanceSettings& settings, unsigned version);
};
}
