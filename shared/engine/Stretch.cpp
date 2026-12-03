#include "Sampler.hpp"
#include <limits>
#ifdef __APPLE__
#define SIGNALSMITH_USE_ACCELERATE
#endif
#include "../../dep/signalsmith/signalsmith-stretch.h"

namespace foundsound {
struct StretchState {
    signalsmith::stretch::SignalsmithStretch<float> engine{0};
    signalsmith::stretch::SignalsmithStretch<float> monoEngine{0};
    std::array<std::array<float, 32>, 2> output{};
    std::array<std::array<float, 64>, 2> input{};
    std::array<std::vector<float>, 2> preRoll;
    double rate = 0., inputPosition = 0., inputRemainder = 0., step = 0.;
    double sourceStep=0.;
    int sourceRate=0;
    int channels=0;
    float transpose = std::numeric_limits<float>::quiet_NaN();
    LoopRegion region;
    int primeRemaining = 0, seekRemaining = 0;
    size_t cursor = 32;
};

namespace {
struct StretchInput {
    const Sample* sample = nullptr;
    double position = 0., step = 0.;
    const LoopRegion& region;
    // Fading after pitch processing would modulate the new pitch at the old loop frequency.
    float edgeGain(double position) const {
        if(!region.loop||region.crossfade||region.end-region.begin<=2.)return 1.f;
        position=region.wrap(position);
        double centre=position-region.begin+.5,span=region.end-region.begin;
        if(centre>=span)centre-=span;
        float gain=float(std::clamp(std::min(centre,span-centre)/std::max(region.fade,1e-12),0.,1.));
        return gain*gain*(3.f-2.f*gain);
    }
    struct Channel {
        const StretchInput& input;
        int channel;
        float operator[](int index) const {
            double position=input.position+index*input.step;
            return input.region.read(*input.sample,channel,position,true)*input.edgeGain(position);
        }
    };
    Channel operator[](int channel) const { return {*this, channel}; }
};
}

Player::Player() = default;
Player::~Player() = default;
Player::Player(Player&&) noexcept = default;
Player& Player::operator=(Player&&) noexcept = default;

void Player::prepareStretch(double engineRate) {
    if (!std::isfinite(engineRate) || engineRate < 1000. || engineRate > 768000.) return;
    if (stretch && stretch->rate == engineRate) return;
    if (!stretch) stretch = std::make_unique<StretchState>();
    auto& state = *stretch;
    state.engine.presetDefault(2, float(engineRate), true);
    // Both configurations are prepared off the audio thread; only the source's one is rendered.
    state.monoEngine.presetDefault(1, float(engineRate), true);
    for (auto& channel : state.preRoll) channel.resize(state.engine.outputLatency());
    state.rate = engineRate;
    state.sourceRate=0;
    state.channels=0;
    state.transpose = std::numeric_limits<float>::quiet_NaN();
    stretchPrimeFrames = state.engine.outputLatency();
    stretchReset = true; scanActive = false; stretchSeek=false;tailCount=tailCursor=boundsHold=0;tailRelease=false;
}

int Player::stretchLatencyFrames() const {
    return stretch ? (stretch->engine.outputLatency() + 7) / 8 : 0;
}
bool Player::stretchReady() const {return !stretchPriming||(stretch&&stretch->primeRemaining==0);}
int Player::stretchSeekInterval() const {return stretch?stretch->engine.intervalSamples():0;}

std::array<float, 2> Player::tickStretch(StretchState* playback, const Sample* sample, double engineRate, const LoopRegion& region,
        float pitch, float durationRatio, double& readPosition, bool& reset, bool& priming, int primeRate) {
    if (!playback || playback->rate != engineRate || sample->rate <= 0) { playing = false; return {}; }
    auto& state = *playback;
    int channels=sample->isMono()?1:2;
    auto& engine=sample->isMono()?state.monoEngine:state.engine;
    if(state.channels!=channels) {
        state.channels=channels;reset=true;
        state.transpose=std::numeric_limits<float>::quiet_NaN();
    }
    if(state.sourceRate!=sample->rate){state.sourceRate=sample->rate;state.sourceStep=sample->rate/engineRate;}
    const double inputStep = state.sourceStep * (region.reverse&&!region.pendulum ? -1. : 1.);
    double seekPosition=region.pendulum&&region.reverse?2.*(region.end-1.)-readPosition:readPosition;
    if (state.transpose != pitch) {
        engine.setTransposeSemitones(pitch);
        state.transpose = pitch;
    }
    if (state.seekRemaining > 0) --state.seekRemaining;
    if (reset) {
        engine.reset();
        const int count = engine.inputLatency();
        StretchInput input{sample, seekPosition, inputStep, region};
        engine.seek(input, count, 1. / durationRatio);
        state.primeRemaining = engine.outputLatency();
        state.inputPosition = seekPosition + count * inputStep;
        state.inputRemainder = 0.;
        state.cursor = state.output[0].size();
        state.region = region;
        state.seekRemaining = 0;
        reset = false;
        stretchSeek=false;
    } else if (stretchSeek||(!state.primeRemaining && state.cursor == state.output[0].size())) {
        bool settingsChanged = (!region.pendulum&&state.region.reverse != region.reverse) || state.region.loop != region.loop ||
            state.region.crossfade != region.crossfade || state.region.pendulum != region.pendulum;
        bool boundsChanged = state.region.begin != region.begin || state.region.end != region.end;
        if (stretchSeek||settingsChanged || (boundsChanged && !state.seekRemaining)) {
            // Fast slice changes must not restart unfinished pre-roll indefinitely.
            state.inputPosition = seekPosition + inputStep * (engine.inputLatency() + (engine.outputLatency()-state.primeRemaining) / double(durationRatio));
            const int count = engine.seekLength();
            StretchInput input{sample, state.inputPosition - count * inputStep, inputStep, region};
            engine.seek(input, count, 1. / durationRatio);
            state.inputRemainder = 0.;
            state.region = region;
            state.seekRemaining = engine.intervalSamples();
            if(stretchSeek){state.cursor=state.output[0].size();stretchSeek=false;}
        }
    }
    state.region.fadeSeconds = region.fadeSeconds;
    state.region.fade = std::min((state.region.end - state.region.begin) * .25,
        state.region.fadeSeconds * sample->rate);
    auto process = [&](int inputCount, int outputCount) {
        StretchInput input{sample, state.inputPosition, std::abs(inputStep) * (state.region.reverse&&!state.region.pendulum ? -1. : 1.), state.region};
        for(int i=0;i<inputCount;++i) {
            double position=input.position+i*input.step;
            float edge=input.edgeGain(position);
            if(channels==1)state.input[0][i]=input.region.read(*input.sample,0,position,true)*edge;
            else {
                auto frame=input.region.read(*input.sample,position,true);
                for(int c=0;c<2;++c)state.input[c][i]=frame[c]*edge;
            }
        }
        engine.process(state.input, inputCount, state.output, outputCount);
        state.inputPosition += inputCount * input.step;
    };
    if (state.primeRemaining > 0) {
        // Amortise pre-roll to avoid a spike when voices start together.
        int outputCount = std::min(primeRate, state.primeRemaining);
        state.inputRemainder += outputCount / double(durationRatio);
        int inputCount = int(state.inputRemainder);
        state.inputRemainder -= inputCount;
        process(inputCount, outputCount);
        for (int c = 0; c < channels; ++c) for (int i = 0; i < outputCount; ++i)
            state.preRoll[c][state.primeRemaining - 1 - i] = -state.output[c][i];
        state.primeRemaining -= outputCount;
        if (!state.primeRemaining) engine.addOutput(state.preRoll, engine.outputLatency());
        priming = true;
        return {};
    }
    priming = false;
    if (state.cursor == state.output[0].size()) {
        state.inputRemainder += state.output[0].size() / double(durationRatio);
        const int count = int(state.inputRemainder);
        state.inputRemainder -= count;
        process(count, int(state.output[0].size()));
        if(state.region.pendulum) {
            double period=2.*(state.region.end-state.region.begin-1.);
            if(period>0.){double phase=state.inputPosition-state.region.begin;state.inputPosition=state.region.begin+phase-std::floor(phase/period)*period;}
        }else if (state.region.loop) state.inputPosition = state.region.wrap(state.inputPosition);
        state.step = inputStep / durationRatio;
        state.cursor = 0;
    }
    std::array<float, 2> frame{state.output[0][state.cursor], state.output[channels-1][state.cursor]};
    ++state.cursor;
    readPosition += region.pendulum&&region.reverse?-std::abs(state.step):state.step;
    if (!std::isfinite(frame[0]) || !std::isfinite(frame[1])) {
        reset = true;
        return {};
    }
    return frame;
}
}
