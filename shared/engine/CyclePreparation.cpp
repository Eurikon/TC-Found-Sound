#include "CyclePreparation.hpp"
#include "Sampler.hpp"
#include <pffft.h>
#include <stdexcept>
#include <chrono>

namespace foundsound {
std::unique_ptr<CycleTable> prepareCycle(const CycleRequest& request,const std::function<bool()>& cancelled) {
    if(!request.sample||request.sample->left.empty()||request.sample->rate<=0||
            (!request.sample->isMono()&&request.sample->right.size()!=request.sample->left.size())||!std::isfinite(request.begin)||
            !std::isfinite(request.end)||!std::isfinite(request.fadeMs)||request.begin<0.||request.end>request.sample->left.size()||request.end<=request.begin||
            request.direction<CycleDirection::Forward||request.direction>CycleDirection::Pendulum)
        throw std::invalid_argument("Invalid cycle selection");
    double span=request.end-request.begin;
    double period=request.direction==CycleDirection::Pendulum?2.*std::max(1.,span-1.):span;
    if(period>131072.)throw std::runtime_error("Shorten the selection for Pitch lock");
    size_t size=32;while(size_t(std::ceil(period))>size)size*=2;
    auto table=std::make_unique<CycleTable>();table->source=request;
    size_t frames=0;
    for(int harmonics=int(size/2);;harmonics/=2) {
        auto& level=table->levels[table->levelCount++];
        level={frames,std::max(size_t(32),size_t(harmonics)*16),harmonics};frames+=level.length;
        if(!harmonics)break;
    }
    for(int channel=0;channel<(request.sample->isMono()?1:2);++channel)table->channels[channel].resize(frames);
    std::unique_ptr<PFFFT_Setup,decltype(&pffft_destroy_setup)> forward(pffft_new_setup(size,PFFFT_REAL),&pffft_destroy_setup);
    if(!forward)throw std::bad_alloc();
    std::vector<float> input(size),spectrum(size*2),filtered(size*16),output(size*8),scratch(size*8);
    LoopRegion region{request.begin,request.end,std::min(span*.25,
        (request.crossfade?std::clamp(request.fadeMs,1.f,250.f)*.001:.002)*request.sample->rate),true,false,request.crossfade};
    region.lower=size_t(request.begin);region.upper=size_t(std::ceil(request.end));
    for(int channel=0;channel<(request.sample->isMono()?1:2);++channel) {
        for(size_t i=0;i<size;++i) {
            if(!(i%1024)&&cancelled&&cancelled())return {};
            double point=double(i)/size;
            if(request.direction==CycleDirection::Reverse){point=1.-point;point-=std::floor(point);}
            if(request.direction==CycleDirection::Pendulum)point=1.-std::abs(2.*point-1.);
            double position=request.begin+point*(request.direction==CycleDirection::Pendulum?std::max(0.,span-1.):span);
            float value=region.read(*request.sample,channel,position,true);
            if(!request.crossfade&&span>2.)value*=float(std::clamp(std::min(position-request.begin+.5,request.end-position-.5)/std::max(region.fade,1e-12),0.,1.));
            if(!std::isfinite(value))throw std::runtime_error("Invalid cycle audio");
            input[i]=value;
        }
        pffft_transform_ordered(forward.get(),input.data(),spectrum.data(),scratch.data(),PFFFT_FORWARD);
        for(size_t index=0;index<table->levelCount;++index) {
            if(cancelled&&cancelled())return {};
            const auto& level=table->levels[index];
            std::fill(filtered.begin(),filtered.end(),0.f);
            for(int harmonic=1;harmonic<=level.harmonics;++harmonic) {
                if(harmonic==int(size/2))filtered[size_t(harmonic)*2]=spectrum[1]/float(size*2);
                else {
                    filtered[size_t(harmonic)*2]=spectrum[size_t(harmonic)*2]/float(size);
                    filtered[size_t(harmonic)*2+1]=spectrum[size_t(harmonic)*2+1]/float(size);
                }
            }
            std::unique_ptr<PFFFT_Setup,decltype(&pffft_destroy_setup)> transform(pffft_new_setup(level.length,PFFFT_REAL),&pffft_destroy_setup);
            if(!transform)throw std::bad_alloc();
            pffft_transform_ordered(transform.get(),filtered.data(),output.data(),scratch.data(),PFFFT_BACKWARD);
            for(size_t i=0;i<level.length;++i) {
                if(!std::isfinite(output[i]))throw std::runtime_error("Invalid prepared cycle");
                table->channels[channel][level.offset+i]=output[i];
            }
        }
    }
    return table;
}
CyclePreparation::~CyclePreparation() {
    stopping.store(true);
    wake.notify_one();
    if (worker.joinable()) worker.join();
}

void CyclePreparation::setSource(std::shared_ptr<const Sample> sample) {
    std::lock_guard<std::mutex> lock(mutex);
    if (request.sample == sample) return;
    request = {};
    request.sample = std::move(sample);
    generation.fetch_add(1);
    error.clear(); errorChanged.store(true);
    pending = false;
    seenRegion = ~uint64_t(0);
    prepared.prepared.store(nullptr);
    if (!worker.joinable()) {
        if (!request.sample) return;
        tables.reserve(11);
        worker = std::thread(&CyclePreparation::run, this);
    }
    cleanup = true;
    wake.notify_one();
}

void CyclePreparation::publish(const Sample* sample, double begin, double end, CycleDirection direction, bool crossfade, float fadeMs) {
    if (region.sample.load() == sample && region.begin.load() == begin && region.end.load() == end &&
            region.direction.load() == int(direction) && region.crossfade.load() == crossfade && region.fadeMs.load() == fadeMs) return;
    region.version.fetch_add(1);
    region.sample.store(sample); region.begin.store(begin); region.end.store(end);
    region.direction.store(int(direction)); region.crossfade.store(crossfade); region.fadeMs.store(fadeMs);
    region.version.fetch_add(1);
}

void CyclePreparation::collectRetired() {
    if (!retired.load()) return;
    std::lock_guard<std::mutex> lock(mutex);
    cleanup = true;
    wake.notify_one();
}

bool CyclePreparation::takeError(std::string& value) {
    if (!errorChanged.exchange(false)) return false;
    std::lock_guard<std::mutex> lock(mutex);
    value = error;
    return true;
}

void CyclePreparation::collect() {
    bool retained = false;
    tables.erase(std::remove_if(tables.begin(), tables.end(), [&](const auto& table) {
        if (prepared.prepared.load() == table.get()) return false;
        for (auto& hazard : prepared.hazards) {
            if (hazard.load() == table.get()) { retained = true; return false; }
        }
        return true;
    }), tables.end());
    retired.store(retained);
}

void CyclePreparation::run() {
    std::unique_lock<std::mutex> lock(mutex);
    while (!stopping.load()) {
        auto ready = [&] { return stopping.load() || cleanup || pending; };
        // Sample region changes off-thread even while Rack is not drawing the panel.
        if (request.sample || retired.load()) wake.wait_for(lock, std::chrono::milliseconds(16), ready);
        else wake.wait(lock, ready);
        if (stopping.load()) break;
        uint64_t version = region.version.load();
        if (!(version & 1u) && version != seenRegion) {
            auto nextRequest = request;
            const auto* sample = region.sample.load();
            nextRequest.begin = region.begin.load(); nextRequest.end = region.end.load();
            nextRequest.direction = CycleDirection(region.direction.load()); nextRequest.crossfade = region.crossfade.load();
            nextRequest.fadeMs = region.fadeMs.load();
            if (version == region.version.load()) {
                seenRegion = version;
                if (nextRequest.sample && nextRequest.sample.get() == sample && !(nextRequest == request)) {
                    request = std::move(nextRequest);
                    generation.fetch_add(1);
                    pending = true;
                    error.clear(); errorChanged.store(true);
                }
            }
        }
        collect(); cleanup = false;
        if (!pending) continue;
        pending = false;
        auto current = request;
        uint64_t requestGeneration = generation.load();
        uint64_t requestVersion = region.version.load();
        lock.unlock();
        std::unique_ptr<CycleTable> next;
        std::string failure;
        try {
            next = prepareCycle(current, [&] {
                return stopping.load() || generation.load() != requestGeneration || region.version.load() != requestVersion;
            });
        } catch (const std::exception& exception) { failure = exception.what(); }
        lock.lock();
        if (stopping.load() || generation.load() != requestGeneration || region.version.load() != requestVersion) continue;
        if (!next && failure.empty()) continue;
        collect();
        size_t bytes = 0;
        for (const auto& table : tables) bytes += table->bytes();
        if (next && bytes + next->bytes() > 128u * 1024u * 1024u) {
            next.reset();
            failure = "Shorten the selection: Pitch lock memory limit reached";
        }
        const auto* published = next.get();
        if (next) tables.push_back(std::move(next));
        prepared.prepared.store(published);
        error = std::move(failure); errorChanged.store(true);
        collect();
    }
}
}
