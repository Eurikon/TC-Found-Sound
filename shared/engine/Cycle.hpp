#pragma once
#include "Audio.hpp"
#include <atomic>

namespace foundsound {
enum class CycleDirection { Forward, Reverse, Pendulum };
struct CycleRequest {
    std::shared_ptr<const Sample> sample;
    double begin=0.,end=0.;
    CycleDirection direction=CycleDirection::Forward;
    bool crossfade=false;
    float fadeMs=2.f;
    bool operator==(const CycleRequest& other) const {
        return sample==other.sample&&begin==other.begin&&end==other.end&&direction==other.direction&&
            crossfade==other.crossfade&&fadeMs==other.fadeMs;
    }
};
struct CycleTable {
    struct Level { size_t offset=0,length=0;int harmonics=0; };
    struct ReadBand {size_t index=0;float mix=0.f;};
    CycleRequest source;
    std::array<std::vector<float>,2> channels;
    std::array<Level,20> levels{};
    size_t levelCount=0;
    size_t bytes() const { return sizeof(*this)+(channels[0].capacity()+channels[1].capacity())*sizeof(float); }
    ReadBand bandFor(double step,bool sourcePhase=false) const;
    std::array<float,2> read(double phase,double step,bool sourcePhase=false,const ReadBand* band=nullptr) const;
};
std::unique_ptr<CycleTable> prepareCycle(const CycleRequest& request,const std::function<bool()>& cancelled={});
struct CycleExchange {
    std::atomic<const CycleTable*> prepared{nullptr};
    // Each voice needs two protected tables while crossfading, including audition.
    std::array<std::atomic<const CycleTable*>,18> hazards{};
};
class CycleVoice {
    CycleExchange* exchange=nullptr;
    std::array<const CycleTable*,2> tables{};
    int current=0;
    double phase=0.,step=0.,previousRate=0.,previousHz=0.,previousPitch=0.;
    float blend=1.f;
    struct ReadCache {double step=0.;bool valid=false,sourcePhase=false;CycleTable::ReadBand band;};
    mutable std::array<ReadCache,2> readCaches{};
    std::array<float,2> readTable(int slot,double point,double increment,bool sourcePhase) const;
public:
    int reader=0;
    CycleVoice()=default;
    ~CycleVoice(){reset();}
    CycleVoice(const CycleVoice&)=delete;
    CycleVoice& operator=(const CycleVoice&)=delete;
    void reset();
    bool acquire(CycleExchange* source,const Sample* sample,double initialPhase);
    std::array<float,2> read(double phase,double step,bool sourcePhase=false) const;
    void advanceBlend(double rate);
    std::array<float,2> tick(double rate,double hz,float pitch);
    double sourcePosition() const;
};
}
