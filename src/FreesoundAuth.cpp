#include "FreesoundAuth.hpp"
#include <array>
#include <stdexcept>
#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/rand.h>
#include <openssl/sha.h>

namespace foundsound {
namespace {
std::string base64Url(const unsigned char* bytes) {
    std::array<unsigned char, 45> encoded{};
    if (EVP_EncodeBlock(encoded.data(), bytes, 32) != 44)
        throw std::runtime_error("Could not prepare secure authorisation");
    std::string result(reinterpret_cast<char*>(encoded.data()), 43);
    for (char& c : result) { if (c == '+') c = '-'; else if (c == '/') c = '_'; }
    return result;
}
std::string challengeDigest(const std::string& verifier) {
    std::array<unsigned char, SHA256_DIGEST_LENGTH> digest{};
    if (!SHA256(reinterpret_cast<const unsigned char*>(verifier.data()), verifier.size(), digest.data()))
        throw std::runtime_error("Could not prepare secure authorisation");
    return base64Url(digest.data());
}
}
FreesoundAuth::~FreesoundAuth() { clear(); }
void FreesoundAuth::clear() noexcept {
    if (!verifier.empty()) OPENSSL_cleanse(verifier.data(), verifier.size());
    verifier.clear(); pendingClient.clear();
    deadline = {};
}
std::string FreesoundAuth::begin(const std::string& client) {
    clear();
    if (client.empty()) throw std::runtime_error("Set your client ID first");
    std::array<unsigned char, 32> random{};
    if (RAND_bytes(random.data(), int(random.size())) != 1)
        throw std::runtime_error("Could not generate secure authorisation");
    try {
        verifier = base64Url(random.data());
        OPENSSL_cleanse(random.data(), random.size());
        auto digest = challengeDigest(verifier);
        pendingClient = client;
        deadline = std::chrono::steady_clock::now() + std::chrono::minutes(10);
        return digest;
    } catch (...) { OPENSSL_cleanse(random.data(), random.size()); clear(); throw; }
}
FreesoundAuth::Grant FreesoundAuth::finish(const std::string& client, const std::string& response) {
    if (verifier.empty() || pendingClient != client || std::chrono::steady_clock::now() >= deadline) {
        clear();
        throw std::runtime_error("Start authorisation again before finishing setup");
    }
    if (response.size() > 1024) throw std::runtime_error("Paste the authorisation code shown by Freesound");
    auto first = response.find_first_not_of(" \t\r\n"), last = response.find_last_not_of(" \t\r\n");
    std::string code = first == std::string::npos ? "" : response.substr(first, last - first + 1);
    if (code.empty() || code.size() > 512)
        throw std::runtime_error("Paste the authorisation code shown by Freesound");
    for (unsigned char c : code)
        if (c < 32 || c > 126) throw std::runtime_error("Invalid authorisation code");
    Grant grant{std::move(code), std::move(verifier)};
    clear();
    return grant;
}
}
