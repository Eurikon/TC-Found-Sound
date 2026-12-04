#include "FoundSoundService.hpp"
#include "Analysis.hpp"
#include <rack.hpp>
#include <curl/curl.h>
#include <chrono>
#include <fstream>
#include <stdexcept>
#include <cctype>
#include <ctime>
#include <cerrno>
#include <filesystem>
#include <sstream>

namespace foundsound {
namespace {
std::string str(json_t* value) { return json_is_string(value) ? json_string_value(value) : ""; }
std::string field(json_t* object, const char* name) { return str(json_object_get(object, name)); }
std::string escaped(const std::string& value) {
    CURL* curl = curl_easy_init();
    if (!curl) throw std::runtime_error("Network unavailable");
    char* text = curl_easy_escape(curl, value.c_str(), int(value.size()));
    std::string result = text ? text : "";
    curl_free(text); curl_easy_cleanup(curl);
    return result;
}
struct CredentialsChanged : std::runtime_error {
    CredentialsChanged() : std::runtime_error("Freesound credentials changed; reconnect Freesound") {}
};
std::string readSettings(const std::string& path) {
    std::unique_ptr<FILE, decltype(&std::fclose)> file(std::fopen(path.c_str(), "rb"), &std::fclose);
    if (!file) {
        if (errno == ENOENT) return {};
        throw std::runtime_error("Could not read plugin settings");
    }
    char buffer[16385];
    size_t size = std::fread(buffer, 1, sizeof(buffer), file.get());
    if (std::ferror(file.get()) || size > 16384) throw std::runtime_error("Invalid plugin settings file");
    return std::string(buffer, size);
}
std::string settings(const std::string& path, const std::string* value = nullptr, bool remove = false,
        const std::string* expected = nullptr) {
    static std::mutex fileMutex;
    std::lock_guard<std::mutex> lock(fileMutex);
    if (expected && readSettings(path) != *expected) throw CredentialsChanged();
    if (remove) {
        if (rack::system::exists(path) && !rack::system::remove(path)) throw std::runtime_error("Could not remove saved credentials");
        return {};
    }
    if (value) {
        std::string directory = rack::system::getDirectory(path);
        rack::system::createDirectories(directory);
        if (!rack::system::isDirectory(directory)) throw std::runtime_error("Could not create plugin settings directory");
        std::string temporary = path + ".tmp";
        std::unique_ptr<FILE, decltype(&std::fclose)> file(std::fopen(temporary.c_str(), "wb"), &std::fclose);
        if (!file) throw std::runtime_error("Could not write plugin settings");
        bool written = std::fwrite(value->data(), 1, value->size(), file.get()) == value->size();
        if (std::fclose(file.release()) != 0) written = false;
        if (!written || !rack::system::rename(temporary, path)) {
            rack::system::remove(temporary);
            throw std::runtime_error("Could not save plugin settings");
        }
        return {};
    }
    return readSettings(path);
}
void saveSecrets(const std::string& path, const std::string& key, const std::string& client, const std::string& access,
        const std::string& refresh, int64_t expires, const std::string* expected = nullptr) {
    std::unique_ptr<json_t, decltype(&json_decref)> json(json_pack("{s:s,s:s,s:s,s:s,s:I,s:s}", "apiKey", key.c_str(), "clientId", client.c_str(), "accessToken", access.c_str(), "refreshToken", refresh.c_str(), "expiresAt", json_int_t(expires), "revision", newFileId().c_str()), &json_decref);
    if (!json) throw std::bad_alloc();
    std::unique_ptr<char, decltype(&std::free)> data(json_dumps(json.get(), JSON_INDENT(2)), &std::free);
    if (!data) throw std::bad_alloc();
    std::string text(data.get());
    settings(path, &text, false, expected);
}
struct Transfer {
    std::vector<uint8_t> data;
    size_t limit = 0;
    std::atomic<bool>* stop = nullptr;
    CURL* curl = nullptr;
    std::mutex* mutex = nullptr;
    View* view = nullptr;
    std::shared_ptr<const View>* cachedView = nullptr;
    std::atomic<uint64_t>* generation = nullptr;
    uint64_t selection = 0;
    const std::atomic<int>* maxMinutes = nullptr;
    double duration = 0.;
    std::atomic<uint64_t>* searchGeneration = nullptr;
    uint64_t search = 0;
};
size_t received(char* ptr, size_t size, size_t count, void* user) {
    auto* transfer = static_cast<Transfer*>(user);
    if (transfer->maxMinutes && transfer->duration > transfer->maxMinutes->load() * 60.) return 0;
    if (size && count > transfer->limit / size) return 0;
    size_t bytes = size * count;
    if (transfer->stop->load() || (transfer->selection && transfer->generation->load() != transfer->selection) ||
            (transfer->search && transfer->searchGeneration->load() != transfer->search) || bytes > transfer->limit - transfer->data.size()) return 0;
    try { transfer->data.insert(transfer->data.end(), ptr, ptr + bytes); } catch (...) { return 0; }
    return bytes;
}
int progress(void* user, curl_off_t total, curl_off_t receivedBytes, curl_off_t, curl_off_t) {
    auto* transfer = static_cast<Transfer*>(user);
    if (transfer->maxMinutes && transfer->duration > transfer->maxMinutes->load() * 60.) return 1;
    if (transfer->stop->load() || (transfer->selection && transfer->generation->load() != transfer->selection) ||
            (transfer->search && transfer->searchGeneration->load() != transfer->search)) return 1;
    if (transfer->view) {
        long http = 0;
        curl_easy_getinfo(transfer->curl, CURLINFO_RESPONSE_CODE, &http);
        if (http >= 200 && http < 300) {
            try {
                std::lock_guard<std::mutex> lock(*transfer->mutex);
                if (transfer->view->downloadReceived != uint64_t(std::max<curl_off_t>(0, receivedBytes)) ||
                        transfer->view->downloadTotal != uint64_t(std::max<curl_off_t>(0, total))) transfer->cachedView->reset();
                transfer->view->downloadReceived = uint64_t(std::max<curl_off_t>(0, receivedBytes));
                transfer->view->downloadTotal = uint64_t(std::max<curl_off_t>(0, total));
            } catch (...) { return 1; }
        }
    }
    return 0;
}
}

bool trustedUrl(const std::string& url, bool apiOnly) {
    if (url.find("https://") != 0 || url.find_first_of("\r\n\\") != std::string::npos) return false;
    size_t end = url.find('/', 8);
    std::string host = url.substr(8, end == std::string::npos ? end : end - 8);
    if (host == "freesound.org") return true;
    return !apiOnly && host == "cdn.freesound.org";
}
std::string licenseName(const std::string& url) {
    if (url == "Creative Commons 0") return "CC0";
    if (url == "Attribution") return "CC BY";
    if (url == "Attribution NonCommercial") return "CC BY-NC";
    if (url.find("/zero/") != std::string::npos) return "CC0";
    if (url.find("/by-nc/") != std::string::npos) return "CC BY-NC";
    if (url.find("/by/") != std::string::npos) return "CC BY";
    if (url.find("sampling+") != std::string::npos) return "Sampling+";
    return url.empty() ? "Unknown licence" : "View licence";
}
Sound parseSound(json_t* object) {
    Sound sound;
    if (!json_is_object(object)) return sound;
    sound.local = json_is_true(json_object_get(object, "local"));
    if (sound.local) sound.localPath = field(object, "localPath");
    sound.id = sound.local ? 0 : json_integer_value(json_object_get(object, "id"));
    sound.name = field(object, "name").substr(0, 256);
    sound.author = field(object, "username").substr(0, 128);
    sound.license = field(object, "license").substr(0, 512);
    sound.source = sound.id > 0 ? "https://freesound.org/s/" + std::to_string(sound.id) + "/" : "";
    sound.duration = json_number_value(json_object_get(object, "duration"));
    sound.preview = field(json_object_get(object, "previews"), "preview-hq-mp3");
    if (sound.preview.empty()) sound.preview = field(object, "preview");
    if (sound.local || !trustedUrl(sound.preview)) sound.preview.clear();
    return sound;
}
json_t* soundJson(const Sound& sound) {
    return json_pack("{s:I,s:s,s:s,s:s,s:s,s:f,s:b,s:s}", "id", json_int_t(sound.id), "name", sound.name.c_str(),
        "username", sound.author.c_str(), "license", sound.license.c_str(), "preview", sound.preview.c_str(),
        "duration", sound.duration, "local", int(sound.local), "localPath", sound.local ? sound.localPath.c_str() : "");
}
Service::Service(std::string cachePath, std::string caPath, std::string settingsPath) : cache(std::move(cachePath)), caFile(std::move(caPath)), settingsFile(std::move(settingsPath)) {
    assigned.store(nullptr);
    for (auto& pointer : hazards) pointer.store(nullptr);
    submit([this] {
        std::string saved = settings(settingsFile);
        if (saved.empty()) return;
        std::unique_ptr<json_t, decltype(&json_decref)> json(json_loadb(saved.data(), saved.size(), JSON_REJECT_DUPLICATES, nullptr), &json_decref);
        if (!json_is_object(json.get())) throw std::runtime_error("Invalid plugin settings file");
        key = field(json.get(), "apiKey"); client = field(json.get(), "clientId"); access = field(json.get(), "accessToken"); refresh = field(json.get(), "refreshToken");
        if (key.size() > 256 || !std::all_of(key.begin(), key.end(), [](unsigned char c){ return std::isalnum(c); }) ||
            client.size() > 128 || !std::all_of(client.begin(), client.end(), [](unsigned char c){ return std::isalnum(c) || c == '-'; })) {
            key.clear(); client.clear(); access.clear(); refresh.clear();
            throw std::runtime_error("Invalid credentials in plugin settings");
        }
        tokenExpires = json_integer_value(json_object_get(json.get(),"expiresAt"));
        std::lock_guard<std::mutex> lock(mutex);
        cachedView.reset();
        state.clientId = client;
        state.connected = !key.empty(); state.authorized = state.connected && !client.empty() && !access.empty();
        if (state.connected) state.accountStatus = state.status = "Credentials loaded from plugin settings";
    }, 0, true);
    worker = std::thread([this] { run(); });
}
Service::~Service() {
    { std::lock_guard<std::mutex> lock(mutex); stopping.store(true); }
    wake.notify_all();
    if (worker.joinable()) worker.join();

}
void Service::submit(std::function<void()> fn, uint64_t selection, bool account, uint64_t search) {
    std::lock_guard<std::mutex> lock(mutex);
    if ((selection && selection != selectionGeneration.load()) || (search && search != searchGeneration.load())) return;
    tasks.push_back({std::move(fn), selection, account, search}); wake.notify_one();
    cachedView.reset();
}
uint64_t Service::nextSelection() {
    std::lock_guard<std::mutex> lock(mutex);
    uint64_t generation = ++selectionGeneration;
    cachedView.reset();
    tasks.erase(std::remove_if(tasks.begin(), tasks.end(), [](const Task& task) { return task.selection != 0; }), tasks.end());
    state.assigning = false;
    state.pendingLocal = false; state.loadingLocal = false; state.error.clear();
    state.downloading = false; state.downloadComplete = false;
    return generation;
}
bool Service::cancelled() const {
    return stopping.load() || (activeSelection && selectionGeneration.load() != activeSelection) ||
        (activeSearch && searchGeneration.load() != activeSearch);
}
void Service::run() {
    bool cleanupPending = false;
    while (!stopping.load()) {
        Task task;
        {
            std::unique_lock<std::mutex> lock(mutex);
            if (cleanupPending) wake.wait_for(lock, std::chrono::milliseconds(500), [this] { return stopping.load() || !tasks.empty() || cleanupRequested; });
            else wake.wait(lock, [this] { return stopping.load() || !tasks.empty() || cleanupRequested; });
            cleanupRequested = false;
            if (stopping.load()) break;
            if (!tasks.empty()) { task = std::move(tasks.front()); tasks.pop_front(); cachedView.reset(); state.busy = true; }
        }
        if (task.run) {
            activeSelection = task.selection; activeSearch = task.search;
            bool failed = true;
            try { if (!cancelled()) task.run(); failed = false; }
            catch (const std::bad_alloc&) { if (!cancelled()) status("Not enough memory to complete this operation", task.account); }
            catch (const CredentialsChanged& e) {
                authorization.clear();
                key.clear(); client.clear(); access.clear(); refresh.clear(); tokenExpires = 0;
                std::lock_guard<std::mutex> lock(mutex); cachedView.reset();
                state.connected = state.authorized = false; state.clientId.clear(); state.accountStatus = e.what();
                if (!cancelled()) { state.status = e.what(); if (!task.account) state.error = e.what(); }
            }
            catch (const std::exception& e) { if (!cancelled()) { status(e.what(), task.account); if (!task.account) { std::lock_guard<std::mutex> lock(mutex); cachedView.reset(); state.error = e.what(); } } }
            catch (...) { if (!cancelled()) status("Operation failed", task.account); }
            std::lock_guard<std::mutex> lock(mutex);
            cachedView.reset();
            if (task.selection == selectionGeneration.load()) {
                state.assigning = false;
                if (failed && state.error.empty()) state.error = state.status;
                state.loadingLocal = false;
            }
            state.busy = false; activeSelection = activeSearch = 0;
        }
        cleanupPending = collect();
    }
}
void Service::status(const std::string& text, bool account) {
    std::lock_guard<std::mutex> lock(mutex);
    if (state.status == text && (!account || state.accountStatus == text)) return;
    cachedView.reset();
    state.status = text;
    if (account) state.accountStatus = text;
}
void Service::report(const std::string& text) {
    std::lock_guard<std::mutex> lock(mutex);
    if (state.error == text) return;
    cachedView.reset(); state.error = text;
}
std::shared_ptr<const View> Service::view() {
    std::lock_guard<std::mutex> lock(mutex);
    return viewLocked();
}
std::shared_ptr<const View> Service::viewLocked() {
    int minutes = maxFileMinutes.load();
    bool exclude = filterOverDuration.load();
    if (!cachedView || viewMaxMinutes != minutes || viewExclude != exclude) {
        auto copy = std::make_shared<View>(state);
        copy->busy = copy->busy || !tasks.empty();
        if (!copy->busy && !copy->showingAssigned && copy->preview && searchReusable &&
                searchExclude == exclude && (!searchExclude || searchMaxMinutes == minutes)) {
            copy->previewPrevious = previewPage > 1 && !previewAtStart;
            copy->previewNext = previewHasNext && !previewAtEnd;
            for (int i = 0; i < int(previewResults.size()); ++i) {
                const auto& sound = previewResults[i];
                if (!sound.local && !(std::isfinite(sound.duration) && sound.duration > 0. && sound.duration <= minutes * 60.)) continue;
                if (i < previewIndex) copy->previewPrevious = true;
                if (i > previewIndex) copy->previewNext = true;
            }
        }
        cachedView = std::move(copy); viewMaxMinutes = minutes; viewExclude = exclude;
    }
    return cachedView;
}
bool Service::takeEdit(SampleEdit& edit) {
    std::lock_guard<std::mutex> lock(mutex);
    if (edits.empty()) return false;
    edit = std::move(edits.front()); edits.pop_front(); return true;
}
void Service::keep(const std::shared_ptr<Sample>& sample) {
    if (std::find(retained.begin(), retained.end(), sample) == retained.end()) retained.push_back(sample);
}
bool Service::collect() {
    bool pending = false;
    retained.erase(std::remove_if(retained.begin(), retained.end(), [this, &pending](const std::shared_ptr<Sample>& sample) {
        if (sample.get() == selected.load() || sample.get() == assigned.load()) return false;
        if (sample.use_count() != 1) { pending = true; return false; }
        for (auto it = hazards.rbegin(); it != hazards.rend(); ++it) if (it->load() == sample.get()) { pending = true; return false; }
        return true;
    }), retained.end());
    return pending;
}
size_t Service::memoryAvailable() {
    collect();
    size_t used = 0;
    for (const auto& sample : retained) used += (sample->left.capacity() + sample->right.capacity() +
        sample->peakBlocks[0].capacity() + sample->peakBlocks[1].capacity()) * sizeof(float);
    return used < 768 * 1024 * 1024 ? 768 * 1024 * 1024 - used : 0;
}
std::vector<uint8_t> Service::request(const std::string& inputUrl, const std::string& authorization, const std::string& post, bool audio, double audioDuration) {
    if (!trustedUrl(inputUrl, !audio)) throw std::runtime_error("Untrusted Freesound URL");
    static std::mutex rateMutex;
    static std::chrono::steady_clock::time_point nextRequest;
    std::chrono::steady_clock::time_point scheduled;
    {
        std::lock_guard<std::mutex> lock(rateMutex);
        scheduled = std::max(std::chrono::steady_clock::now(), nextRequest);
        nextRequest = scheduled + std::chrono::milliseconds(2100);
    }
    while (std::chrono::steady_clock::now() < scheduled) {
        if (cancelled()) throw std::runtime_error("Request cancelled");
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    std::string url = inputUrl;
    for (int redirect = 0; redirect < 4; ++redirect) {
        CURL* curl = curl_easy_init();
        if (!curl) throw std::runtime_error("Network unavailable");
        if (cancelled()) { curl_easy_cleanup(curl); throw std::runtime_error("Request cancelled"); }
        if (audio && audioDuration > maxFileMinutes.load() * 60.) {
            curl_easy_cleanup(curl); throw std::runtime_error("Sound exceeds maximum file duration");
        }
        Transfer transfer{{}, audio ? std::min(size_t(128 * 1024 * 1024), memoryAvailable() / 3) : size_t(2 * 1024 * 1024), &stopping, curl, &mutex, audio ? &state : nullptr, &cachedView, &selectionGeneration, activeSelection};
        transfer.maxMinutes = audio ? &maxFileMinutes : nullptr; transfer.duration = audioDuration;
        transfer.searchGeneration = &searchGeneration; transfer.search = activeSearch;
        curl_slist* headers = nullptr;
        if (!authorization.empty() && trustedUrl(url, true)) headers = curl_slist_append(headers, ("Authorization: " + authorization).c_str());
        curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
        curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
        curl_easy_setopt(curl, CURLOPT_USERAGENT, "TC-Found-Sound/2.0.0");
        curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
        curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
        curl_easy_setopt(curl, CURLOPT_CAINFO, caFile.c_str());
        curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
        curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 10L);
        curl_easy_setopt(curl, CURLOPT_TIMEOUT, audio ? 120L : 25L);
        curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, received);
        curl_easy_setopt(curl, CURLOPT_WRITEDATA, &transfer);
        curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, progress);
        curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &transfer);
        curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
        if (!post.empty()) { curl_easy_setopt(curl, CURLOPT_POSTFIELDS, post.c_str()); curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, long(post.size())); }
        CURLcode code = curl_easy_perform(curl);
        long http = 0; curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http);
        char* redirectUrl = nullptr; curl_easy_getinfo(curl, CURLINFO_REDIRECT_URL, &redirectUrl);
        std::string nextUrl = redirectUrl ? redirectUrl : "";
        curl_slist_free_all(headers); curl_easy_cleanup(curl);
        if (audio && audioDuration > maxFileMinutes.load() * 60.) throw std::runtime_error("Sound exceeds maximum file duration");
        if (code != CURLE_OK) throw std::runtime_error(code == CURLE_WRITE_ERROR ?
            (audio && transfer.limit < 128 * 1024 * 1024 ? "Sample memory limit reached" : "Response too large or download interrupted") :
            "Network error: check connection and retry");
        if (http >= 300 && http < 400 && audio && trustedUrl(nextUrl)) { url = nextUrl; continue; }
        if (http == 401) throw std::runtime_error("Credentials expired or invalid; reconnect Freesound");
        if (http == 429) throw std::runtime_error("Freesound request limit reached; try again later");
        if (http == 404) throw std::runtime_error("Sound is no longer available");
        if (http < 200 || http >= 300) throw std::runtime_error("Freesound rejected request (HTTP " + std::to_string(http) + ")");
        return std::move(transfer.data);
    }
    throw std::runtime_error("Too many download redirects");
}
void Service::setCredentials(std::string apiKey, std::string clientId) {
    submit([this, apiKey, clientId] {
        authorization.clear();
        if (apiKey.empty() || apiKey.size() > 256 || !std::all_of(apiKey.begin(), apiKey.end(), [](unsigned char c){ return std::isalnum(c); }))
            throw std::runtime_error("Enter the API key from your Freesound application");
        if (clientId.size() > 128 || !std::all_of(clientId.begin(), clientId.end(), [](unsigned char c){ return std::isalnum(c) || c == '-'; }))
            throw std::runtime_error("Invalid client ID");
        for (;;) {
            if (cancelled()) return;
            std::string saved = settings(settingsFile);
            std::unique_ptr<json_t, decltype(&json_decref)> json(json_loadb(saved.data(), saved.size(), JSON_REJECT_DUPLICATES, nullptr), &json_decref);
            bool same = field(json.get(), "apiKey") == apiKey && field(json.get(), "clientId") == clientId;
            std::string token = same ? field(json.get(), "accessToken") : "", renewal = same ? field(json.get(), "refreshToken") : "";
            int64_t expires = same ? json_integer_value(json_object_get(json.get(), "expiresAt")) : 0;
            try {
                if (same) settings(settingsFile, nullptr, false, &saved);
                else saveSecrets(settingsFile, apiKey, clientId, token, renewal, expires, &saved);
            }
            catch (const CredentialsChanged&) { continue; }
            access = std::move(token); refresh = std::move(renewal); tokenExpires = expires;
            break;
        }
        key = apiKey; client = clientId;
        { std::lock_guard<std::mutex> lock(mutex); cachedView.reset(); state.clientId = client; state.connected = true; state.authorized = !client.empty() && !access.empty(); }
        status("Saved in plugin settings", true);
    }, 0, true);
}
void Service::forgetCredentials() {
    submit([this] {
        authorization.clear();
        settings(settingsFile, nullptr, true); key.clear(); client.clear(); access.clear(); refresh.clear(); tokenExpires = 0;
        std::lock_guard<std::mutex> lock(mutex); cachedView.reset(); state.connected = state.authorized = false;
        state.clientId.clear();
        state.accountStatus = state.status = "Credentials removed";
    }, 0, true);
}
void Service::beginAuthorization() {
    submit([this] {
        if (client.empty() || key.empty()) { status("Set API key and client ID first", true); return; }
        savedCredentials();
        auto challenge = authorization.begin(client);
        rack::system::openBrowser("https://freesound.org/apiv2/oauth2/authorize/?client_id=" + escaped(client) +
            "&response_type=code&redirect_uri=" + escaped(FreesoundAuth::redirectUri) +
            "&code_challenge=" + challenge + "&code_challenge_method=S256");
        status("After authorising, copy the code shown by Freesound and paste it here", true);
    }, 0, true);
}
void Service::authorize(const std::string& response) {
    submit([this, response] {
        if (key.empty() || client.empty()) throw std::runtime_error("Set API key and client ID first");
        std::string saved = savedCredentials();
        auto grant = authorization.finish(client, response);
        auto data = request("https://freesound.org/apiv2/oauth2/access_token/", "", "client_id=" + escaped(client) +
            "&client_secret=" + escaped(key) +
            "&grant_type=authorization_code&redirect_uri=" + escaped(FreesoundAuth::redirectUri) +
            "&code=" + escaped(grant.code) + "&code_verifier=" + grant.verifier);
        json_t* json = json_loadb(reinterpret_cast<const char*>(data.data()), data.size(), 0, nullptr);
        if (!json) throw std::runtime_error("Invalid authorisation response");
        std::string token = field(json, "access_token"), renewal = field(json, "refresh_token");
        int64_t expires = int64_t(std::time(nullptr)) + std::max<json_int_t>(0, json_integer_value(json_object_get(json, "expires_in")) - 60);
        json_decref(json);
        if (token.empty()) throw std::runtime_error("Authorisation failed");
        saveSecrets(settingsFile, key, client, token, renewal, expires, &saved);
        access = std::move(token); refresh = std::move(renewal); tokenExpires = expires;
        { std::lock_guard<std::mutex> lock(mutex); cachedView.reset(); state.authorized = true; }
        status("Authorised: original downloads available", true);
    }, 0, true);
}
std::string Service::savedCredentials() {
    std::string saved = settings(settingsFile);
    std::unique_ptr<json_t, decltype(&json_decref)> json(json_loadb(saved.data(), saved.size(), JSON_REJECT_DUPLICATES, nullptr), &json_decref);
    if (!json_is_object(json.get()) || field(json.get(), "apiKey") != key || field(json.get(), "clientId") != client)
        throw CredentialsChanged();
    access = field(json.get(), "accessToken"); refresh = field(json.get(), "refreshToken");
    tokenExpires = json_integer_value(json_object_get(json.get(), "expiresAt"));
    return saved;
}
void Service::refreshAccess() {
    static std::timed_mutex refreshMutex;
    std::unique_lock<std::timed_mutex> renewalLock(refreshMutex, std::defer_lock);
    while (!renewalLock.try_lock_for(std::chrono::milliseconds(50)))
        if (cancelled()) throw std::runtime_error("Request cancelled");
    if (cancelled()) throw std::runtime_error("Request cancelled");
    std::string saved = savedCredentials();
    if (!access.empty() && std::time(nullptr) < tokenExpires) return;
    if (refresh.empty()) throw std::runtime_error("CONNECT: authorise originals");
    auto data = request("https://freesound.org/apiv2/oauth2/access_token/", "", "client_id=" + escaped(client) + "&client_secret=" + escaped(key) + "&grant_type=refresh_token&refresh_token=" + escaped(refresh));
    json_t* json = json_loadb(reinterpret_cast<const char*>(data.data()), data.size(), 0, nullptr);
    if (!json) throw std::runtime_error("Could not refresh authorisation");
    std::string token = field(json, "access_token"), renewal = field(json, "refresh_token");
    int64_t expires = int64_t(std::time(nullptr)) + std::max<json_int_t>(0, json_integer_value(json_object_get(json, "expires_in")) - 60);
    json_decref(json);
    if (token.empty()) throw std::runtime_error("Reconnect Freesound to download originals");
    if (renewal.empty()) renewal = refresh;
    saveSecrets(settingsFile, key, client, token, renewal, expires, &saved);
    access = std::move(token); refresh = std::move(renewal); tokenExpires = expires;
}
bool Service::canReuseSearch(const std::string& query, int filter) {
    std::lock_guard<std::mutex> lock(mutex);
    return searchReusable && searchQuery == query && searchFilter == filter &&
        searchExclude == filterOverDuration.load() && (!searchExclude || searchMaxMinutes == maxFileMinutes.load());
}
void Service::navigatePreview(int direction) {
    if (direction != -1 && direction != 1) return;
    Sound sound;
    std::string query;
    int filter, page;
    {
        std::lock_guard<std::mutex> lock(mutex);
        if (state.busy || !tasks.empty() || state.showingAssigned || !state.preview || !searchReusable ||
                searchExclude != filterOverDuration.load() || (searchExclude && searchMaxMinutes != maxFileMinutes.load())) return;
        for (int i = previewIndex + direction; i >= 0 && i < int(previewResults.size()); i += direction)
            if (canDownload(previewResults[i])) { sound = previewResults[i]; break; }
        query = searchQuery; filter = searchFilter; page = previewPage + direction;
        if (!sound.id && (direction < 0 ? page < 1 || previewAtStart : !previewHasNext || previewAtEnd)) return;
        if (sound.id) {
            cachedView.reset();
            state.results = previewResults; state.page = previewPage; state.next = previewHasNext;
        }
    }
    if (sound.id) select(sound);
    else search(query, filter, page, direction);
}
void Service::search(const std::string& query, int filter, int page, int previewDirection) {
    uint64_t generation = ++searchGeneration;
    bool exclude = filterOverDuration.load();
    int maxMinutes = maxFileMinutes.load();
    uint64_t selection = selectionGeneration.load();
    {
        std::lock_guard<std::mutex> lock(mutex);
        if (generation != searchGeneration.load()) return;
        cachedView.reset();
        tasks.erase(std::remove_if(tasks.begin(), tasks.end(), [](const Task& task) { return task.search != 0; }), tasks.end());
        if (!previewDirection && (page <= 1 || searchQuery != query || searchFilter != filter || searchExclude != exclude || (exclude && searchMaxMinutes != maxMinutes))) {
            previewIndex = -1; previewResults.clear(); previewPage = 1; previewHasNext = false;
            previewAtStart = previewAtEnd = false;
        }
        searchQuery = query; searchFilter = filter; searchExclude = exclude; searchMaxMinutes = maxMinutes; searchReusable = true;
        if (!previewDirection) {
            state.results.clear(); state.totalResults = 0; state.next = false; state.page = std::max(1,page);
        }
    }
    submit([this, query, filter, page, generation, exclude, maxMinutes, previewDirection, selection] {
        if (generation != searchGeneration.load()) return;
        try {
          for (int currentPage = std::max(1,page);; currentPage += previewDirection) {
            if (generation != searchGeneration.load() || (previewDirection && selection != selectionGeneration.load())) return;
            if (key.empty()) throw std::runtime_error("Connect Freesound using the top-right button");
            if (query.size() > 256) throw std::runtime_error("Search query is too long");
            status("Searching Freesound...");
            std::string url = "https://freesound.org/apiv2/search/?query=" + escaped(query) + "&page_size=5&page=" + std::to_string(currentPage) + "&fields=id,name,username,license,duration,previews";
            std::string filters;
            if (filter == 1) filters = "license:\"Creative Commons 0\"";
            if (filter == 2) filters = "license:\"Attribution\"";
            if (exclude) {
                if (!filters.empty()) filters += " ";
                filters += "duration:[0 TO " + std::to_string(maxMinutes * 60) + "]";
            }
            if (!filters.empty()) url += "&filter=" + escaped(filters);
            auto data = request(url, "Token " + key);
            if (generation != searchGeneration.load() || (previewDirection && selection != selectionGeneration.load())) return;
            json_t* json = json_loadb(reinterpret_cast<const char*>(data.data()), data.size(), 0, nullptr);
            if (!json) throw std::runtime_error("Invalid search response");
            std::vector<Sound> results;
            json_t* count = json_object_get(json, "count");
            if (!json_is_integer(count) || json_integer_value(count) < 0) {
                json_decref(json); throw std::runtime_error("Invalid search result count");
            }
            int64_t totalResults = json_integer_value(count);
            json_t* list = json_object_get(json, "results");
            size_t i; json_t* item;
            json_array_foreach(list, i, item) { Sound sound = parseSound(item); if (sound.id > 0) results.push_back(std::move(sound)); }
            bool next = json_is_string(json_object_get(json, "next")); json_decref(json);
            Sound candidate;
            if (previewDirection) for (int i = previewDirection > 0 ? 0 : int(results.size())-1; i >= 0 && i < int(results.size()); i += previewDirection)
                if (canDownload(results[i])) { candidate = results[i]; break; }
            {
                std::lock_guard<std::mutex> lock(mutex);
                if (generation != searchGeneration.load() || (previewDirection && selection != selectionGeneration.load())) return;
                cachedView.reset();
                state.results = std::move(results); state.page = currentPage; state.next = next; state.totalResults = totalResults;
                if (!previewDirection && previewIndex < 0) {
                    previewResults = state.results; previewPage = currentPage; previewHasNext = next;
                    if (state.preview && !state.preview->sound.local) for (int i = 0; i < int(previewResults.size()); ++i)
                        if (previewResults[i].id == state.preview->sound.id) { previewIndex = i; break; }
                }
                state.status = state.results.empty() ? "No matching sounds" : "Select a sound to download its preview";
                if (previewDirection && !candidate.id && (previewDirection < 0 ? currentPage <= 1 : !next)) {
                    if (previewDirection < 0) previewAtStart = true; else previewAtEnd = true;
                    state.status = "No more available search results";
                    return;
                }
            }
            if (candidate.id) { select(candidate); return; }
            if (!previewDirection) return;
          }
        } catch (...) {
            std::lock_guard<std::mutex> lock(mutex);
            if (generation != searchGeneration.load() || (previewDirection && selection != selectionGeneration.load())) return;
            cachedView.reset();
            searchReusable = false;
            throw;
        }
    }, previewDirection ? selection : 0, false, generation);
}
std::shared_ptr<Sample> Service::download(const Sound& sound, bool original) {
    if (sound.local || sound.id <= 0) throw std::runtime_error("Select a Freesound sound first");
    if (!canDownload(sound)) throw std::runtime_error("Sound exceeds maximum file duration or has no valid duration");
    status(original ? "Downloading original..." : "Downloading preview...");
    if (original) refreshAccess();
    if (cancelled()) throw std::runtime_error("Load cancelled");
    std::string url = original ? "https://freesound.org/apiv2/sounds/" + std::to_string(sound.id) + "/download/" : sound.preview;
    {
        std::lock_guard<std::mutex> lock(mutex);
        cachedView.reset();
        ++state.downloadId; state.downloadReceived = 0; state.downloadTotal = 0;
        state.downloading = true; state.downloadComplete = false; state.downloadOriginal = original;
    }
    std::shared_ptr<CachedFile> file;
    try {
        std::filesystem::create_directories(cache);
        file = std::make_shared<CachedFile>((std::filesystem::path(cache) / (newFileId() + ".audio")).string());
        auto data = request(url, original ? "Bearer " + access : "", "", true, sound.duration);
        if (cancelled()) throw std::runtime_error("Load cancelled");
        std::ofstream output(file->path, std::ios::binary | std::ios::trunc);
        output.write(reinterpret_cast<const char*>(data.data()), std::streamsize(data.size()));
        output.close();
        if (!output) throw std::runtime_error("Cannot save downloaded sound");
        std::lock_guard<std::mutex> lock(mutex);
        cachedView.reset();
        state.downloadReceived = data.size(); state.downloadTotal = data.size();
        state.downloading = false; state.downloadComplete = true;
    } catch (...) {
        std::lock_guard<std::mutex> lock(mutex); cachedView.reset(); state.downloading = false;
        throw;
    }
    auto sample = decode(file->path, sound, original, memoryAvailable(), [this] { return cancelled(); });
    if (!canDownload(sample->sound)) throw std::runtime_error("Sound exceeds maximum file duration");
    sample->cachedFile = file;
    if (original) {
        status("Analysing sound...");
        analyse(*sample, [this] { return cancelled(); });
    }
    if (cancelled()) throw std::runtime_error("Load cancelled");
    if (!canDownload(sample->sound)) throw std::runtime_error("Sound exceeds maximum file duration");
    keep(sample);
    return sample;
}
std::shared_ptr<Sample> Service::loadEntry(SampleFile& entry) {
    for (const auto& sample : retained) {
        if (sample->fingerprint == entry.fingerprint && sample->sound.id == entry.sound.id &&
                sample->original == entry.original && sample->sound.local == entry.sound.local &&
                sample->sound.localPath == entry.sound.localPath &&
                !(entry.sound.local && !entry.cachedFile && entry.path == entry.sound.localPath)) {
            if (!entry.cachedFile) entry.cachedFile = sample->cachedFile;
            entry.path = entry.cachedFile ? entry.cachedFile->path : sample->path;
            entry.analysis = sample->analysis;
            return sample;
        }
    }
    auto file = entry.cachedFile;
    if (!file && !(entry.sound.local && !entry.sound.localPath.empty() && entry.path == entry.sound.localPath))
        file = cacheAudioFile(entry.path, cache, [this] { return cancelled(); }, entry.fingerprint);
    auto sample = decode(file ? file->path : entry.path, entry.sound, entry.original, memoryAvailable(), [this] { return cancelled(); });
    if (!entry.fingerprint.empty() && sample->fingerprint != entry.fingerprint)
        throw std::runtime_error("Saved sample identity does not match file");
    if (!entry.analysis) entry.analysis = readAnalysis(entry.path + ".analysis.json", sample->fingerprint, sample->left.size());
    if (entry.analysis) sample->analysis = entry.analysis;
    sample->cachedFile = file;
    analyse(*sample, [this] { return cancelled(); });
    entry.fingerprint = sample->fingerprint; entry.path = sample->path; entry.cachedFile = file;
    entry.analysis = sample->analysis;
    keep(sample);
    return sample;
}
void Service::select(const Sound& sound) {
    if (!canDownload(sound)) { report("Sound exceeds maximum file duration or has no valid duration"); return; }
    uint64_t generation = nextSelection();
    {
        std::lock_guard<std::mutex> lock(mutex);
        cachedView.reset();
        state.preview.reset(); selected.store(nullptr); state.showingAssigned = false;
        cleanupRequested = true; wake.notify_one();
        previewIndex = -1;
        if (searchReusable) for (int i = 0; i < int(state.results.size()); ++i) if (state.results[i].id == sound.id) {
            previewResults = state.results; previewIndex = i; previewPage = state.page; previewHasNext = state.next;
            previewAtStart = previewAtEnd = false; break;
        }
        state.status = "Loading preview...";
    }
    submit([this, sound] {
        auto sample = download(sound, false);
        std::lock_guard<std::mutex> lock(mutex);
        if (cancelled()) return;
        cachedView.reset();
        state.preview = sample; selected.store(sample.get()); state.status = "Preview ready";
    }, generation);
}
void Service::showAssigned() {
    nextSelection();
    std::lock_guard<std::mutex> lock(mutex);
    cachedView.reset();
    state.showingAssigned = true;
}
void Service::selectLocal(const std::string& path) {
    if (path.empty()) return;
    uint64_t generation = nextSelection();
    {
        std::lock_guard<std::mutex> lock(mutex);
        cachedView.reset();
        state.preview.reset(); selected.store(nullptr); state.showingAssigned = false;
        cleanupRequested = true; wake.notify_one();
        state.loadingLocal = true; state.downloading = false; state.downloadComplete = false;
        ++state.downloadId; state.downloadReceived = 0; state.downloadTotal = 0;
        state.status = "Loading local sample...";
    }
    submit([this, path] {
        if (!std::filesystem::is_regular_file(path)) throw std::runtime_error("Choose an audio file");
        Sound sound; sound.local = true; sound.name = std::filesystem::path(path).filename().string();
        sound.localPath = std::filesystem::absolute(path).string();
        auto sample = decode(sound.localPath, sound, true, memoryAvailable(), [this] { return cancelled(); });
        if (!canDownload(sample->sound)) throw std::runtime_error("Sound exceeds maximum file duration");
        status("Analysing local sample...");
        analyse(*sample, [this] { return cancelled(); });
        if (cancelled()) return;
        if (!canDownload(sample->sound)) throw std::runtime_error("Sound exceeds maximum file duration");
        keep(sample);
        std::lock_guard<std::mutex> lock(mutex);
        if (cancelled()) return;
        cachedView.reset();
        state.preview = sample; selected.store(sample.get()); state.status = "Local sample ready";
    }, generation);
}
void Service::cancelSelection() { nextSelection(); status("Assignment cancelled"); }
void Service::commitSample(SampleFile file, std::shared_ptr<Sample> sample, bool edit) {
    if (file.sound.present() && !std::filesystem::is_regular_file(file.path))
        throw std::runtime_error("Replacement audio file missing");
    std::lock_guard<std::mutex> lock(mutex);
    if (cancelled()) return;
    if (edit) edits.push_back({state.file, file});
    cachedView.reset();
    state.file = std::move(file); state.sample = std::move(sample); assigned.store(state.sample.get());
    ++state.performanceVersion;
    state.assigning = false; state.showingAssigned = true; state.error.clear();
    state.status = state.sample ? "Sound assigned" : "Sample cleared";
}
void Service::assignSelected() {
    auto current = view();
    auto sample = current->displayed();
    if (!sample || current->showingAssigned) return;
    uint64_t generation = nextSelection();
    { std::lock_guard<std::mutex> lock(mutex); cachedView.reset(); state.assigning = true; state.pendingLocal = sample->sound.local; }
    submit([this, sample]() mutable {
        if (!sample->sound.local && !sample->original) sample = download(sample->sound, true);
        if (cancelled()) return;
        if (!canDownload(sample->sound)) throw std::runtime_error("Sound exceeds maximum file duration");
        SampleFile file{sample->sound, sample->fingerprint, sample->path, sample->original,
            sample->cachedFile, PerformanceSettings(*sample->analysis), sample->analysis};
        if (file.sound.local && !file.cachedFile) {
            file.cachedFile = cacheAudioFile(file.path, cache, [this] { return cancelled(); }, file.fingerprint, false);
            file.path = file.cachedFile->path;
        }
        if (!canDownload(sample->sound)) throw std::runtime_error("Sound exceeds maximum file duration");
        commitSample(std::move(file), sample, true);
    }, generation);
}
void Service::restoreSample(SampleFile entry, bool edit) {
    uint64_t generation = nextSelection();
    submit([this, entry = std::move(entry), edit]() mutable {
        auto sample = entry.sound.present() ? loadEntry(entry) : nullptr;
        commitSample(std::move(entry), std::move(sample), edit);
    }, generation);
}
void Service::clearSample(bool edit) {
    nextSelection();
    std::lock_guard<std::mutex> lock(mutex);
    if (edit && state.file.sound.present()) edits.push_back({state.file, {}});
    cachedView.reset();
    assigned.store(nullptr); state.sample.reset(); state.file = {};
    cleanupRequested = true; wake.notify_one();
    ++state.performanceVersion; state.showingAssigned = true;
    state.error.clear(); state.status = "Sample cleared";
}
void Service::useDetectedTempo() {
    auto sample = view()->sample;
    if (!sample) { report("Assign a sound before using detected tempo"); return; }
    auto generation = selectionGeneration.load();
    submit([this, sample] {
        std::lock_guard<std::mutex> lock(mutex);
        if (cancelled() || state.sample != sample) return;
        cachedView.reset();
        const auto& analysis = *sample->analysis;
        if (analysis.bpm <= 0.) { state.error = "No reliable beat tempo found; use manual BPM"; return; }
        auto& settings = state.file.performance;
        settings.values[SOURCE_BPM] = float(analysis.bpm); settings.values[FIRST_BEAT] = float(analysis.firstBeat);
        settings.present = true; settings.sanitize();
        ++state.performanceVersion;
    }, generation);
}
void Service::updatePerformance(const std::string& fingerprint, const PerformanceSettings& settings, unsigned version) {
    std::lock_guard<std::mutex> lock(mutex);
    if (!state.sample || state.performanceVersion != version || state.file.fingerprint != fingerprint || state.file.performance == settings) return;
    cachedView.reset();
    state.file.performance = settings;
}
}
