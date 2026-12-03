#include "Cycle.hpp"

namespace foundsound {
CycleTable::ReadBand CycleTable::bandFor(double step,bool sourcePhase) const {
    if(!levelCount||!std::isfinite(step))return {};
    step=std::abs(step);
    if(sourcePhase&&source.direction==CycleDirection::Pendulum)step*=.5;
    size_t band=0;
    while(band+1<levelCount&&levels[band].harmonics&&step>.45/levels[band].harmonics)++band;
    return {band,levels[band].harmonics?float(std::clamp(step*levels[band].harmonics/.45*2.-1.,0.,1.)):0.f};
}
std::array<float,2> CycleTable::read(double phase,double step,bool sourcePhase,const ReadBand* prepared) const {
    std::array<float,2> result{};
    if(!levelCount||!std::isfinite(phase)||!std::isfinite(step))return result;
    phase-=std::floor(phase);step=std::abs(step);
    if(sourcePhase) {
        if(source.direction==CycleDirection::Reverse)phase=phase==0.?0.:1.-phase;
        else if(source.direction==CycleDirection::Pendulum){phase*=.5;step*=.5;}
    }
    auto band=prepared?*prepared:bandFor(step);
    bool mono=source.sample&&source.sample->isMono();
    for(int channel=0;channel<(mono?1:2);++channel)for(int side=0;side<2;++side) {
        float weight=side?band.mix:1.f-band.mix;
        if(weight==0.f)continue;
        const auto& level=levels[std::min(band.index+size_t(side),levelCount-1)];
        double position=phase*level.length;size_t i=size_t(position),mask=level.length-1;
        const float* wave=channels[channel].data()+level.offset;
        float t=float(position-i),a=wave[(i-1)&mask],b=wave[i&mask],c=wave[(i+1)&mask],d=wave[(i+2)&mask];
        float value=b+.5f*t*(c-a+t*(2.f*a-5.f*b+4.f*c-d+t*(3.f*(b-c)+d-a)));
        result[channel]+=weight*value;
    }
    if(mono)result[1]=result[0];
    return result;
}
void CycleVoice::reset() {
    if(exchange)for(int i=0;i<2;++i)exchange->hazards[size_t(reader+i)].store(nullptr);
    exchange=nullptr;tables.fill(nullptr);readCaches={};current=0;phase=0.;blend=1.f;previousRate=previousHz=previousPitch=0.;
}
bool CycleVoice::acquire(CycleExchange* source,const Sample* sample,double initialPhase) {
    if(source!=exchange||(tables[current]&&tables[current]->source.sample.get()!=sample))reset();
    if(!source)return false;
    exchange=source;
    if(blend<1.f)return tables[current]!=nullptr;
    const auto* candidate=exchange->prepared.load();
    if(candidate==tables[current])return candidate!=nullptr;
    if(!candidate){reset();return false;}
    int target=tables[current]?1-current:current;
    exchange->hazards[size_t(reader+target)].store(candidate);
    if(candidate!=exchange->prepared.load()) {exchange->hazards[size_t(reader+target)].store(nullptr);return tables[current]!=nullptr;}
    if(!candidate||candidate->source.sample.get()!=sample) {
        exchange->hazards[size_t(reader+target)].store(nullptr);return tables[current]!=nullptr;
    }
    bool first=!tables[current];tables[target]=candidate;readCaches[target]={};
    if(first){phase=std::isfinite(initialPhase)?initialPhase-std::floor(initialPhase):0.;blend=1.f;}
    else blend=0.f;
    current=target;return true;
}
std::array<float,2> CycleVoice::readTable(int slot,double point,double increment,bool sourcePhase) const {
    auto& cache=readCaches[slot];
    if(!cache.valid||cache.step!=increment||cache.sourcePhase!=sourcePhase) {
        cache.valid=true;cache.step=increment;cache.sourcePhase=sourcePhase;
        cache.band=tables[slot]->bandFor(increment,sourcePhase);
    }
    return tables[slot]->read(point,increment,sourcePhase,&cache.band);
}
std::array<float,2> CycleVoice::read(double point,double increment,bool sourcePhase) const {
    if(!tables[current])return {};
    auto frame=readTable(current,point,increment,sourcePhase);
    if(blend<1.f) {
        auto old=readTable(1-current,point,increment,sourcePhase);float weight=blend*blend*(3.f-2.f*blend);
        for(int channel=0;channel<2;++channel)frame[channel]=old[channel]+weight*(frame[channel]-old[channel]);
    }
    return frame;
}
void CycleVoice::advanceBlend(double rate) {
    if(blend<1.f&&std::isfinite(rate)&&rate>0.) {
        blend=std::min(1.f,blend+float(1./(.005*rate)));
        if(blend==1.f){tables[1-current]=nullptr;exchange->hazards[size_t(reader+1-current)].store(nullptr);}
    }
}
std::array<float,2> CycleVoice::tick(double rate,double hz,float pitch) {
    if(!tables[current]||!std::isfinite(rate)||rate<=0.||!std::isfinite(hz)||hz<=0.||!std::isfinite(pitch))return {};
    if(rate!=previousRate||hz!=previousHz||pitch!=previousPitch) {
        step=hz/rate*std::exp2(std::clamp(double(pitch),-96.,96.)/12.);
        previousRate=rate;previousHz=hz;previousPitch=pitch;
    }
    auto frame=read(phase,step,false);
    advanceBlend(rate);
    phase+=step;phase-=std::floor(phase);return frame;
}
double CycleVoice::sourcePosition() const {
    if(!tables[current])return 0.;
    const auto& request=tables[current]->source;double point=phase;
    if(request.direction==CycleDirection::Reverse){point=1.-point;point-=std::floor(point);}
    if(request.direction==CycleDirection::Pendulum)point=1.-std::abs(2.*point-1.);
    return request.begin+point*(request.direction==CycleDirection::Pendulum?std::max(0.,request.end-request.begin-1.):request.end-request.begin);
}
}
