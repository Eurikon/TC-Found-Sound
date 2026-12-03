#pragma once
#include "Cycle.hpp"
#include <condition_variable>
#include <mutex>
#include <thread>

namespace foundsound {
class CyclePreparation {
    static_assert(std::atomic<double>::is_always_lock_free && std::atomic<uint64_t>::is_always_lock_free &&
        std::atomic<const Sample*>::is_always_lock_free, "Cycle publication must be lock-free");
    struct Region {
        std::atomic<uint64_t> version{0};
        std::atomic<const Sample*> sample{nullptr};
        std::atomic<double> begin{0.}, end{0.};
        std::atomic<int> direction{0};
        std::atomic<bool> crossfade{false};
        std::atomic<float> fadeMs{2.f};
    } region;
    CycleExchange prepared;
    CycleRequest request;
    std::atomic<uint64_t> generation{0};
    uint64_t seenRegion = 0;
    bool pending = false, cleanup = false;
    std::string error;
    std::vector<std::unique_ptr<CycleTable>> tables;
    std::mutex mutex;
    std::condition_variable wake;
    std::thread worker;
    std::atomic<bool> stopping{false}, retired{false}, errorChanged{false};
    void run();
    void collect();
public:
    ~CyclePreparation();
    CycleExchange* exchange() { return &prepared; }
    void setSource(std::shared_ptr<const Sample> sample);
    void publish(const Sample* sample, double begin, double end, CycleDirection direction, bool crossfade, float fadeMs);
    void collectRetired();
    bool takeError(std::string& value);
};
}
