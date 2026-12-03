#pragma once
#include "Audio.hpp"
#include <type_traits>

namespace foundsound {
struct SourceBounds {
    double begin=0.,end=0.;
};
struct SourceBoundsCache {
    const SourceBounds& get(const Sample& sample,float start,float end) {
        if(previousSample!=&sample||frames!=sample.left.size()||previousStart!=start||previousEnd!=end) {
            previousSample=&sample;frames=sample.left.size();previousStart=start;previousEnd=end;
            bounds.begin=frames?std::min<double>(frames-1,std::clamp<double>(std::isfinite(start)?start:0.f,0.,1.)*frames):0.;
            bounds.end=frames?std::clamp<double>((std::isfinite(end)?end:1.f)*frames,bounds.begin+1.,frames):0.;
        }
        return bounds;
    }
    void clear(){previousSample=nullptr;}
private:
    const Sample* previousSample=nullptr;
    size_t frames=0;
    float previousStart=0.f,previousEnd=1.f;
    SourceBounds bounds;
};
struct LoopRegion {
    double begin = 0., end = 1., fade = 0.;
    bool loop = false, reverse = false, crossfade = false;
    double fadeSeconds = .002;
    bool pendulum = false;
    size_t lower=0,upper=0;
    double wrap(double position) const {
        if (pendulum) {
            double span = end - begin - 1.;
            if (span <= 0.) return begin;
            double phase = position - begin;
            if (phase < 0. || phase >= 2. * span) phase -= std::floor(phase / (2. * span)) * 2. * span;
            return begin + std::min(phase, 2. * span - phase);
        }
        if (position >= begin && position < end) return position;
        double first = begin;
        double span = end - begin;
        if(upper)return first+(position-first-std::floor((position-first)/span)*span);
        return first + std::fmod(std::fmod(position - first, span) + span, span);
    }
private:
    template<class Read>
    auto readSource(double position,size_t frames,Read read) const -> decltype(read(position,lower,upper)) {
        if(pendulum) { if(position<begin||position>end-1.)position=wrap(position); }
        else if(position<begin||position>=end) {
            if(!loop)return {};
            position=wrap(position);
        }
        if(loop&&crossfade&&fade>0.) {
            double outgoing,incoming,weight;
            size_t first=lower,last=upper;
            if(pendulum) {
                double width=std::min(fade,(end-begin-1.)*.25),distance=std::min(position-begin,end-1.-position);
                if(width<=0.||distance>=width)return read(position,first,last);
                weight=(width-distance)/(2.*width);
                double sign=position-begin<end-1.-position?1.:-1.,turn=sign>0.?begin:end-1.;
                outgoing=turn+sign*width*(1.-weight)*(1.-weight);
                incoming=turn+sign*width*weight*weight;
            } else {
                double width=std::min(fade,(end-begin)*.25),half=width*.5;
                first=std::max(lower,size_t(begin));
                last=std::min(upper?upper:frames,size_t(std::ceil(end)));
                if(position>=begin+half&&position<end-half)return read(position,first,last);
                weight=(position<begin+half?position-begin+half:position-end+half)/width;
                outgoing=end-half*(1.-weight)*(1.-weight);
                incoming=begin+half*weight*weight;
            }
            auto value=read(outgoing,first,last),next=read(incoming,first,last);
            weight*=weight*(3.-2.*weight);
            if constexpr(std::is_floating_point_v<decltype(value)>)return value+float(weight)*(next-value);
            else {
                for(int channel=0;channel<2;++channel)value[channel]+=float(weight)*(next[channel]-value[channel]);
                return value;
            }
        }
        return read(position,lower,upper);
    }
public:
    float read(const Sample& sample,int channel,double position,bool cubic=false) const {
        return readSource(position,sample.left.size(),[&](double point,size_t first,size_t last){return sample.valueAt(channel,point,cubic,first,last);});
    }
    std::array<float,2> read(const Sample& sample,double position,bool cubic=false) const {
        if(sample.isMono()) { float value=read(sample,0,position,cubic);return {value,value}; }
        return readSource(position,sample.left.size(),[&](double point,size_t first,size_t last){return sample.frameAt(point,cubic,first,last);});
    }
};
struct StretchState;
struct PlaybackSpeed {
    double get(int sourceRate, double engineRate, double control, bool stretch = false) {
        if (control != previousControl || sourceRate != previousSourceRate ||
                engineRate != previousEngineRate || stretch != previousStretch) {
            speed = sourceRate / engineRate * (stretch ? 1. / control : std::exp2(control / 12.));
            previousSourceRate = sourceRate; previousEngineRate = engineRate;
            previousControl = control; previousStretch = stretch;
        }
        return speed;
    }
private:
    int previousSourceRate = 0;
    double previousEngineRate = 0., previousControl = 0., speed = 0.;
    bool previousStretch = false;
};
struct Player {
private:
    enum class RenderPass { Live, Tail };
public:
    Player();
    ~Player();
    Player(const Player&) = delete;
    Player& operator=(const Player&) = delete;
    Player(Player&&) noexcept;
    Player& operator=(Player&&) noexcept;
    bool stretchReady() const;
    const Sample* last = nullptr;
    double position = 0.;
    bool playing = false;
    uint64_t starts = 0;
    float gain = 0.f;
    void prepareStretch(double engineRate);
    int stretchLatencyFrames() const;
    bool looping() const {return regionInitialized&&previousRegion.loop;}
    void start(const Sample* sample, float start, float endPosition, bool reverse) {
        ++starts;
        startedFromSilence = !playing;
        if (!playing) lastOutput = {};
        transitionOutput = lastOutput;
        transitionGain = playing ? 0.f : 1.f;
        stretchReset = true;
        stretchPriming = false;
        stretchSeek = false; tailCount = tailCursor = boundsHold = 0; tailRelease = false; pendulumActive = false;
        scanActive = false;
        regionInitialized = false;
        neutralSeconds = 0.;
        last = sample;
        if (!sample || sample->left.empty()) { playing = false; return; }
        const size_t count = sample->left.size();
        double begin = std::min<double>(count - 1, std::clamp<double>(std::isfinite(start) ? start : 0.f, 0., 1.) * count);
        double end = std::clamp<double>((std::isfinite(endPosition) ? endPosition : 1.f) * count, begin + 1., count);
        position = reverse ? std::max(begin, end - 1.) : begin;
        playing = true;
        gain = 0.f;
    }
    void handover(const Sample* sample,double rate,float startPosition,float endPosition,float pitch,bool reverse,bool stretchMode,float ratio,bool finish=false,double target=-1.,bool incomingLoop=false) {
        // Internal handovers must not look like new trigger edges.
        uint64_t requestedStarts=starts;
        if(!sample||sample!=last||!regionInitialized) {
            start(sample,startPosition,endPosition,reverse);starts=requestedStarts;if(finish)playing=false;return;
        }
        // Bounded look-ahead preserves the outgoing DSP without a second stretch instance.
        std::array<std::array<float,2>,768> outgoing;
        int frames=int(std::clamp(previousRegion.loop&&incomingLoop&&!finish?.001*rate:
            std::min(.001*rate,.25*std::min(previousRegion.end-previousRegion.begin,
            double(endPosition-startPosition)*sample->left.size())/std::max(previousSpeed,1e-12)),1.,768.));
        LoopRegion old=previousRegion;
        float oldPitch=previousPitch,oldRatio=previousRatio;bool oldStretch=stretchActive;
        for(int i=0;i<frames;++i)outgoing[i]=render(sample,rate,0.f,1.f,
            oldPitch,old.loop,old.reverse,oldStretch,oldRatio,old.crossfade,float(old.fadeSeconds*1000.),RenderPass::Tail,nullptr,old.pendulum);
        bool retainStretch=stretchActive&&stretchMode,retainPriming=stretchPriming;
        if(!finish) {
            start(sample,startPosition,endPosition,reverse);starts=requestedStarts;gain=1.f;transitionGain=1.f;
            if(target>=0.)position=target;
            if(retainStretch){regionInitialized=true;previousRegion=old;stretchActive=true;stretchPriming=retainPriming;stretchReset=false;stretchSeek=true;}
        }
        std::copy_n(outgoing.begin(),frames,tail.begin());tailCount=frames;tailCursor=0;tailRelease=finish;playing=true;
    }
    void retrigger(const Sample* sample,double rate,float startPosition,float endPosition,bool reverse,bool loop) {
        if(!playing||sample!=last||!regionInitialized||!loop||!previousRegion.loop||!std::isfinite(rate)||rate<=0.) {
            start(sample,startPosition,endPosition,reverse);return;
        }
        handover(sample,rate,startPosition,endPosition,previousPitch,reverse,stretchActive,previousRatio,false,-1.,loop);
        ++starts;
    }
    std::array<float, 2> tick(const Sample* sample, double engineRate, float start, float endPosition,
            float pitch, bool loop, bool reverse, bool stretchMode = false, float durationRatio = 1.f, bool crossfade = false, float crossfadeMs = 2.f,const SourceBounds* bounds=nullptr,bool pendulum=false) {
        return render(sample,engineRate,start,endPosition,pitch,loop,reverse,stretchMode,durationRatio,crossfade,crossfadeMs,RenderPass::Live,bounds,pendulum);
    }
private:
    std::array<float,2> render(const Sample* sample,double engineRate,float start,float endPosition,
            float pitch,bool loop,bool reverse,bool stretchMode,float durationRatio,bool crossfade,float crossfadeMs,
            RenderPass pass,const SourceBounds* bounds=nullptr,bool pendulum=false) {
        if (!sample || sample != last || !playing || engineRate <= 0. || !std::isfinite(engineRate)) {
            if (sample != last) { last = sample; playing = false; }
            lastOutput = {};
            return lastOutput;
        }
        const size_t count = sample->left.size();
        if (!count) { lastOutput = {}; return lastOutput; }
        double begin = pass==RenderPass::Tail?previousRegion.begin:bounds?bounds->begin:std::min<double>(count - 1, std::clamp<double>(std::isfinite(start) ? start : 0.f, 0., 1.) * count);
        double end = pass==RenderPass::Tail?previousRegion.end:bounds?bounds->end:std::clamp<double>((std::isfinite(endPosition) ? endPosition : 1.f) * count, begin + 1., count);
        if(pass==RenderPass::Tail) {
            pendulum=previousRegion.pendulum;
            pendulumActive=pendulum&&end-begin>1.;pendulumReverse=previousRegion.reverse;
        }
        if(tailRelease) {
            float t=float(++tailCursor)/tailCount,weight=1.f-t*t*(3.f-2.f*t);
            lastOutput={tail[tailCursor-1][0]*weight,tail[tailCursor-1][1]*weight};
            if(tailCursor==tailCount){playing=false;tailRelease=false;tailCount=tailCursor=0;}
            return lastOutput;
        }
        bool turned=false;
        if(boundsHold>0)--boundsHold;
        if(pass==RenderPass::Live&&pendulum&&pendulumActive&&regionInitialized&&!stretchSeek&&(previousRegion.begin!=begin||previousRegion.end!=end)) {
            if(boundsHold>0||(stretchActive&&stretchPriming)){begin=previousRegion.begin;end=previousRegion.end;}
            else {
                double phase=std::clamp((position-previousRegion.begin)/(previousRegion.end-previousRegion.begin),0.,1.);
                bool backwards=pendulumReverse;
                handover(sample,engineRate,start,endPosition,pitch,backwards,stretchMode,durationRatio,false,begin+phase*std::max(0.,end-begin-1.),true);
                pendulumActive=true;pendulumReverse=backwards;
                boundsHold=std::max(tailCount,stretchMode?stretchSeekInterval():0);
                return tick(sample,engineRate,start,endPosition,pitch,loop,backwards,stretchMode,durationRatio,crossfade,crossfadeMs,bounds,true);
            }
        }
        if(pendulum&&end-begin>1.) {
            if(!pendulumActive){pendulumReverse=false;pendulumActive=true;}
            double span=end-begin-1.;
            if(position<begin||position>begin+span) {
                double phase=pendulumReverse?2.*span-(position-begin):position-begin;
                if(!loop&&phase>2.*span){playing=false;lastOutput={};return lastOutput;}
                phase=std::max(0.,phase);
                if(loop)phase=std::fmod(phase,2.*span);
                pendulumReverse=phase>=span;
                position=begin+(pendulumReverse?2.*span-phase:phase);turned=true;
            }
            reverse=pendulumReverse;if(!stretchMode)crossfade=false;
        }else pendulumActive=false;
        pitch = std::isfinite(pitch) ? std::clamp(pitch, -96.f, 96.f) : 0.f;
        durationRatio = std::isfinite(durationRatio) ? std::clamp(durationRatio, .5f, 2.f) : 1.f;
        bool neutral = std::abs(pitch) <= 1e-5f && std::abs(durationRatio - 1.f) <= 1e-6f;
        neutralSeconds = neutral ? std::min(.02, neutralSeconds + 1. / engineRate) : 0.;
        bool wantedStretch = stretchMode && (!neutral || (regionInitialized && stretchActive && neutralSeconds < .02));
        LoopRegion region{begin, end, 0., loop, reverse, crossfade};
        region.pendulum=pendulum;
        region.fadeSeconds = loop && crossfade ? .001 * (std::isfinite(crossfadeMs) ? std::clamp(crossfadeMs,1.f,250.f) : 2.f) : .002;
        if (!regionInitialized) { stretchActive = wantedStretch; stretchReset = true; }
        bool settingsChanged = regionInitialized && (previousRegion.reverse != reverse ||
            previousRegion.loop != loop || previousRegion.crossfade != crossfade || previousRegion.pendulum != pendulum);
        bool boundsChanged = regionInitialized && (previousRegion.begin != begin || previousRegion.end != end);
        if (pass==RenderPass::Live&&settingsChanged&&!turned&&!stretchSeek) {
            double target=std::clamp(position,begin,end-1.);
            handover(sample,engineRate,start,endPosition,pitch,reverse,stretchMode,durationRatio,false,target,loop);
            return tick(sample,engineRate,start,endPosition,pitch,loop,reverse,stretchMode,durationRatio,crossfade,crossfadeMs,bounds,pendulum);
        }
        // Keep both regions stable until the handover finishes; the next tick supplies the latest target.
        if (scanActive || (!settingsChanged && loop && stretchActive && stretchPriming && regionInitialized)) {
            region.begin = previousRegion.begin; region.end = previousRegion.end;
        } else if (regionInitialized && (wantedStretch != stretchActive ||
                (boundsChanged && !settingsChanged && !stretchSeek && loop && previousRegion.loop))) {
            bool modeChanged = wantedStretch != stretchActive;
            double oldPosition = previousRegion.loop ? previousRegion.wrap(position) : position;
            double phase = (oldPosition - previousRegion.begin) / (previousRegion.end - previousRegion.begin);
            if (modeChanged || !stretchActive) {
                scanRegion = previousRegion; scanPosition = oldPosition;
                scanStretch = stretchActive;
                scanPitch = previousPitch; scanRatio = previousRatio; scanSpeed = previousSpeed;
                scanActive = true; scanGain = 0.f;
                stretchActive = wantedStretch;
                if (stretchActive) stretchReset = true;
            }
            position = begin + phase * (end - begin);
            double nextSpeed = playbackSpeed.get(sample->rate, engineRate, stretchActive ? durationRatio : pitch, stretchActive);
            if (modeChanged && stretchActive && loop)
                position += (reverse ? -nextSpeed : nextSpeed) * ((stretchPrimeFrames + 3) / 4);
            if (scanActive) scanStep = float(1. / std::clamp(.25 * std::min(end - begin, scanRegion.end - scanRegion.begin) /
                std::max(nextSpeed, 1e-12), .001 * engineRate, .002 * engineRate));
        } else if (boundsChanged&&!stretchSeek) {
            transitionOutput = lastOutput; transitionGain = 0.f;
        }
        const double speed = playbackSpeed.get(sample->rate, engineRate, stretchActive ? durationRatio : pitch, stretchActive);
        const double span = region.end - region.begin;
        // Loop fades belong to the source waveform; V/OCT must not reshape them.
        region.fade = std::min(span * .25, region.fadeSeconds * (loop?sample->rate:engineRate*speed));
        previousRegion = region; regionInitialized = true;
        previousSpeed = speed; previousPitch = pitch; previousRatio = durationRatio;
        if (position < region.begin || position >= region.end) {
            if (!loop) { playing = false; lastOutput = {}; return lastOutput; }
            position = region.wrap(position);
        }
        double playedPosition = position;
        std::array<float, 2> result;
        if (stretchActive) {
            result = tickStretch(stretch.get(), sample, engineRate, region, pitch, durationRatio,
                position, stretchReset, stretchPriming, scanActive ? 4 : 8);
        } else {
            result = region.read(*sample, position, stretchMode);
            position += reverse ? -speed : speed;
        }
        if (stretchActive && stretchPriming && !scanActive) gain = 0.f;
        else gain = std::min(1.f, gain + float(1. / std::max(1., loop && startedFromSilence ? .003 * engineRate : std::min(.003 * engineRate, span / std::max(speed, 1e-12) * .25))));
        double centre = playedPosition - region.begin + (loop?.5:speed*.5);
        if (loop && centre >= span) centre -= span;
        float edge = loop && (stretchActive || crossfade || span <= 2.) ? 1.f : float(std::clamp(std::min(centre, span - centre) / std::max(region.fade, 1e-12), 0., 1.));
        edge *= edge * (3.f - 2.f * edge);
        for (float& value : result) value *= edge;
        if (scanActive) {
            const double oldSpan = scanRegion.end - scanRegion.begin;
            scanRegion.fade = std::min(oldSpan * .25, scanRegion.fadeSeconds * (scanRegion.loop?sample->rate:engineRate*scanSpeed));
            if (scanRegion.loop&&!scanRegion.pendulum) scanPosition = scanRegion.wrap(scanPosition);
            double oldCentre = (scanRegion.pendulum?scanRegion.wrap(scanPosition):scanPosition) - scanRegion.begin + (scanRegion.loop?.5:scanSpeed*.5);
            if (scanRegion.loop && oldCentre >= oldSpan) oldCentre -= oldSpan;
            float oldEdge = scanRegion.loop && (scanStretch || scanRegion.crossfade || oldSpan <= 2.) ? 1.f :
                float(std::clamp(std::min(oldCentre, oldSpan - oldCentre) / std::max(scanRegion.fade, 1e-12), 0., 1.));
            oldEdge *= oldEdge * (3.f - 2.f * oldEdge);
            std::array<float, 2> outgoing;
            if (scanStretch) {
                outgoing = tickStretch(stretch.get(), sample, engineRate, scanRegion, scanPitch, scanRatio,
                    scanPosition, stretchReset, stretchPriming, 4);
            } else {
                outgoing = scanRegion.read(*sample, scanPosition, stretchMode);
                scanPosition += scanRegion.reverse ? -scanSpeed : scanSpeed;
            }
            float weight = scanGain * scanGain * (3.f - 2.f * scanGain);
            for (int c = 0; c < 2; ++c) result[c] = outgoing[c] * oldEdge * (1.f - weight) + result[c] * weight;
            if (!stretchActive || !stretchPriming) {
                scanGain = std::min(1.f, scanGain + scanStep);
                if (scanGain >= 1.f) scanActive = false;
            }
        }
        transitionGain = std::min(1.f, transitionGain + float(1. / (.002 * engineRate)));
        for (int c = 0; c < 2; ++c) {
            result[c] *= gain;
            result[c] = transitionOutput[c] + transitionGain * (result[c] - transitionOutput[c]);
        }
        if(tailCursor<tailCount) {
            float t=float(tailCursor+1)/tailCount,weight=t*t*(3.f-2.f*t);
            for(int c=0;c<2;++c)result[c]=tail[tailCursor][c]+weight*(result[c]-tail[tailCursor][c]);
            ++tailCursor;
        }
        lastOutput = result;
        return result;
    }
    PlaybackSpeed playbackSpeed;
    std::unique_ptr<StretchState> stretch;
    LoopRegion previousRegion, scanRegion;
    double scanPosition = 0., scanSpeed = 1., previousSpeed = 1., neutralSeconds = 0.;
    float scanPitch = 0.f, scanRatio = 1.f, previousPitch = 0.f, previousRatio = 1.f;
    float scanGain = 0.f, scanStep = 1.f;
    int stretchPrimeFrames = 0;
    bool scanActive = false, scanStretch = false;
    bool regionInitialized = false;
    bool startedFromSilence = false;
    bool stretchReset = true, stretchActive = false, stretchPriming = false;
    bool stretchSeek = false,pendulumActive=false,pendulumReverse=false,tailRelease=false;
    std::array<std::array<float,2>,768> tail{};
    int tailCount=0,tailCursor=0,boundsHold=0;
    std::array<float, 2> lastOutput{}, transitionOutput{};
    float transitionGain = 1.f;
    int stretchSeekInterval() const;
    std::array<float, 2> tickStretch(StretchState* state, const Sample* sample, double engineRate, const LoopRegion& region,
        float pitch, float durationRatio, double& readPosition, bool& reset, bool& priming, int primeRate);
};
}
