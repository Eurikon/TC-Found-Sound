#pragma once
#include <chrono>
#include <string>

namespace foundsound {
class FreesoundAuth {
    std::string verifier, pendingClient;
    std::chrono::steady_clock::time_point deadline;
public:
    struct Grant { std::string code, verifier; };
    static constexpr const char* redirectUri = "https://freesound.org/home/app_permissions/permission_granted/";
    FreesoundAuth() = default;
    FreesoundAuth(const FreesoundAuth&) = delete;
    FreesoundAuth& operator=(const FreesoundAuth&) = delete;
    ~FreesoundAuth();
    std::string begin(const std::string& client);
    Grant finish(const std::string& client, const std::string& response);
    void clear() noexcept;
};
}
