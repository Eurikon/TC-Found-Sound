#include "plugin.hpp"
#include "FoundSoundService.hpp"
#include "Engine.hpp"
#include "CyclePreparation.hpp"
#include "../shared/include/TCLogo.hpp"
#include <cctype>
#include <filesystem>
#include <map>
#include <set>
#include <patch.hpp>
#include <osdialog.h>

using namespace rack;
using namespace foundsound;

static std::map<std::string, std::shared_ptr<CachedFile>> snapshotAudio;
static void collectSnapshotAudio(history::Action* action, std::set<std::string>& paths) {
    if (auto* group = dynamic_cast<history::ComplexAction*>(action))
        for (auto* child : group->actions) collectSnapshotAudio(child, paths);
    auto collect = [&paths](json_t* root) {
        const char* path = json_string_value(json_object_get(json_object_get(root,"data"),"workingAudio"));
        if (path) paths.insert(path);
    };
    if (auto* change = dynamic_cast<history::ModuleChange*>(action)) { collect(change->oldModuleJ); collect(change->newModuleJ); }
    if (auto* added = dynamic_cast<history::ModuleAdd*>(action)) collect(added->moduleJ);
}
static void collectSnapshotAudio() {
    static double nextCheck = 0.;
    double now = system::getTime();
    if (now < nextCheck) return;
    nextCheck = now + 1.;
    if (snapshotAudio.empty() || !APP->history) return;
    std::set<std::string> paths;
    for (auto* action : APP->history->actions) collectSnapshotAudio(action, paths);
    for (auto it = snapshotAudio.begin(); it != snapshotAudio.end();) {
        if (!paths.count(it->first)) it = snapshotAudio.erase(it);
        else ++it;
    }
}

struct FoundTheme {
    const char* name;
    unsigned accent, deep, pale, muted;
    NVGcolor color(unsigned rgb, unsigned alpha = 255) const {
        auto unpack = [](unsigned value) { return nvgRGB((value >> 16) & 255, (value >> 8) & 255, value & 255); };
        NVGcolor result = unpack(rgb);
        if (rgb == 0xc0b46f) result = unpack(accent);
        if (rgb == 0x8e9c63) result = unpack(pale);
        if (accent != 0xffc050) {
            switch (rgb) {
                case 0xffc050: result = unpack(accent); break;
                case 0xffb000: result = unpack(deep); break;
                case 0xffd385: case 0xffda85: result = unpack(pale); break;
                case 0xcc8d00:
                    result = nvgRGB(std::round(((deep >> 16) & 255) * .8f), std::round(((deep >> 8) & 255) * .8f), std::round((deep & 255) * .8f)); break;
                case 0x99a489: case 0x829074: case 0xa1ae8b: case 0xa8af95:
                case 0xb3bb9b: case 0xc1ccab: case 0xb7c49e: result = unpack(muted); break;
                case 0x505050: result = nvgLerpRGBA(unpack(0x282828), unpack(accent), .45f); break;
                case 0x8a6020: case 0x635037: case 0x625037: case 0x75613b:
                case 0x73603e: case 0x4a4030: result = nvgLerpRGBA(unpack(0x1a1a1a), unpack(accent), .42f); break;
                case 0xe6b060: result = unpack(accent); break;
                case 0x3a3a3a: case 0x37332d: case 0x30382e: case 0x36422b:
                case 0x343a34: case 0x454b42: case 0x3a4032: result = nvgLerpRGBA(unpack(0x282828), unpack(muted), .2f); break;
                case 0x3b311e: result = nvgLerpRGBA(unpack(0x22241e), unpack(accent), .1f); break;
                case 0xe1dac3: case 0xe5ead9: case 0xebebdc: case 0xebebe4:
                    result = nvgLerpRGBA(unpack(pale), unpack(0xffffff), .65f); break;
            }
        }
        result.a = alpha / 255.f;
        return result;
    }
};
static const std::array<FoundTheme, 6> foundThemes{{
    {"Default", 0xffc050, 0xffb000, 0xffd385, 0x99a489},
    {"Copper", 0xe9824b, 0xf69b64, 0xc87950, 0xb3a296},
    {"Glacier", 0x83c9de, 0x91d7ed, 0x70a6b4, 0x96a9ae},
    {"Moss", 0xb8c681, 0xc8cf8a, 0x99a775, 0xa2aa92},
    {"Amethyst", 0xbba0df, 0xc3abe9, 0x9a83b7, 0xa5a0b3},
    {"Ember", 0xe69687, 0xeea08d, 0xb87e73, 0xb1a19b}
}};
static std::shared_ptr<Svg> foundSvg(const std::string& path, int theme, bool knob = false) {
    if (theme <= 0 || theme >= int(foundThemes.size())) return Svg::load(path);
    // Theme copies never mutate Rack's shared SVG cache or another module's appearance.
    static std::map<std::pair<std::string, int>, std::shared_ptr<Svg>> cache;
    auto key = std::make_pair(path, theme);
    auto existing = cache.find(key);
    if (existing != cache.end()) return existing->second;
    auto svg = std::make_shared<Svg>(); svg->loadFile(path);
    if (!svg->handle) return Svg::load(path);
    for (auto* shape = svg->handle->shapes; shape; shape = shape->next) {
        for (auto* paint : {&shape->fill, &shape->stroke}) if (paint->type == NSVG_PAINT_COLOR) {
            unsigned rgb = ((paint->color & 255) << 16) | (paint->color & 0xff00) | ((paint->color >> 16) & 255);
            if (knob && (rgb == 0xededed || rgb == 0xffffff)) rgb = rgb == 0xededed ? 0xffd385 : 0xffc050;
            auto color = foundThemes[theme].color(rgb);
            paint->color = (paint->color & 0xff000000) | unsigned(std::round(color.r * 255.f)) |
                (unsigned(std::round(color.g * 255.f)) << 8) | (unsigned(std::round(color.b * 255.f)) << 16);
        }
    }
    cache.emplace(std::move(key), svg);
    return svg;
}

struct FoundBoundQuantity : ParamQuantity {
    // Gesture intent stays on the UI thread; the engine only sees committed snapped bounds.
    double snapIntent = 0.;
    double eventTravel = 0.;
    int previousSnapMode = 0;
    const Sample* snapSample = nullptr;
    bool relativeInput = false;
    void setValue(float value) override;
    void setDisplayValue(float value) override { setValue(value / 100.f); }
    std::string getDisplayValueString() override { return string::f("%.2f", getDisplayValue()); }
    void reset() override { setValue(defaultValue); }
    void randomize() override { setValue(minValue + random::uniform() * (maxValue - minValue)); }
};
struct FoundStretchQuantity : ParamQuantity {
    void setDisplayValue(float value) override {
        if (std::isfinite(value)) ParamQuantity::setDisplayValue(std::clamp(value, 50.f, 200.f));
    }
    std::string getDisplayValueString() override { return string::f("%.1f", getDisplayValue()); }
};
struct FoundFeatureQuantity : ParamQuantity {
    std::string getDisplayValueString() override;
    void setDisplayValue(float value) override;
    void setDisplayValueString(std::string value) override;
};
struct TCFoundSound : Module {
    enum Params { START, END, PITCH, LOOP, PLAYHEAD_MODE, BROWNIAN_RESET, LINK, PLAYBACK_MODE, STRETCH,
        AUDITION_MODE, LOOP_FADE, FEATURES, CLOCK_PPQN = FEATURES + FEATURE_COUNT,
        START_SNAP, END_SNAP, GRAIN_ATTENUATION, GAIN = GRAIN_ATTENUATION + 3,
        SCATTER_SPEED, CROSSFADE_TIME, PITCH_LOCK, NUM_PARAMS };
    enum Inputs { TRIGGER, VOCT, CLOCK, G_ENV, G_ST, G_SS, G_DIR, RESET, NUM_INPUTS };
    enum Outputs { LEFT, RIGHT, NUM_OUTPUTS };
    enum Lights { NUM_LIGHTS };
    Service service;
    CyclePreparation cycles;
    SampleEngine engine;
    const Sample* cycleSample = nullptr;
    std::string cycleError;
    std::atomic<int> theme{0};
    std::atomic<bool> embedLocalSamples{false};
    const FoundTheme& palette() const { return foundThemes[std::clamp(theme.load(), 0, int(foundThemes.size()) - 1)]; }
    static int featureParam(int feature) { return FEATURES + feature; }
    bool pitchLocked() {
        return params[PITCH_LOCK].getValue() > .5f && params[LOOP].getValue() > .5f &&
            params[featureParam(SLICE_COUNT)].getValue() < .5f;
    }
    float controlledValue(Control control) {
        switch (control) {
            case C_START: return params[START].getValue();
            case C_END: return params[END].getValue();
            case C_LOOP: return params[LOOP].getValue();
            case C_GRAIN: return params[featureParam(GRAIN_ENABLED)].getValue();
            case C_DIRECTION: return float(availableMode(PlayMode(std::clamp(int(std::round(params[PLAYHEAD_MODE].getValue())), 0, 7)),
                params[featureParam(SLICE_COUNT)].getValue() >= 1.f));
            case C_SLICE: return params[featureParam(SLICE_COUNT)].getValue();
            case C_GRID: return params[featureParam(SLICE_GRID)].getValue();
        }
        return 0.f;
    }
    std::array<std::atomic<float>, 4> grainCvValues{};
    std::array<std::atomic<bool>, 4> grainCvActive{};
    std::array<std::atomic<float>, 257> sliceMarkers{};
    std::atomic<int> markerCount{0};
    unsigned seenPerformanceVersion = ~0u;
    int previousDivisions = 0;
    std::atomic<unsigned> auditionCommand{0}, stopCommand{0};
    unsigned lastAuditionCommand = 0, lastStopCommand = 0, displayFrames = 0;
    std::atomic<unsigned> resetCommand{0};
    unsigned lastResetCommand = 0;
    bool previousGrainCv = false;
    float previousStretch = 0.f;
    std::atomic<bool> showingAssigned{true}, playing{false}, auditioning{false};
    std::atomic<float> progress{0.f}, clockBpm{0.f};
    std::atomic<bool> clockConnected{false};
    std::atomic<bool> cyclePolyphonic{false};
    float sampleRate, sampleTime;
    json_t* restoreData = nullptr;
    bool restoreStarted = false;
    std::string storedFingerprint;
    bool storageFailed = false;
    std::string failedFingerprint;

    PerformanceSettings featureSettings() {
        PerformanceSettings result;
        for (int i = 0; i < FEATURE_COUNT; ++i) result.values[i] = params[featureParam(i)].getValue();
        result.markerCount = markerCount.load(); result.gainDb = params[GAIN].getValue();
        result.scatterSpeed = int(params[SCATTER_SPEED].getValue());
        for (int i = 0; i < 257; ++i) result.markers[i] = sliceMarkers[i].load();
        result.present = true; result.sanitize(); return result;
    }
    void syncPerformance(std::shared_ptr<const View> current = {}) {
        if (!current) current = service.view();
        if (seenPerformanceVersion != current->performanceVersion) {
            seenPerformanceVersion = current->performanceVersion;
            const auto& settings = current->file.performance;
            if (settings.present) {
                for (int i = 0; i < FEATURE_COUNT; ++i) getParamQuantity(featureParam(i))->setImmediateValue(settings.values[i]);
                getParamQuantity(GAIN)->setImmediateValue(settings.gainDb);
                getParamQuantity(SCATTER_SPEED)->setImmediateValue(float(settings.scatterSpeed));
            }
            markerCount.store(settings.markerCount);
            for (int i = 0; i < 257; ++i) sliceMarkers[i].store(settings.markers[i]);
            previousDivisions = int(params[featureParam(SLICE_COUNT)].getValue());
        }
        int divisions = int(params[featureParam(SLICE_COUNT)].getValue());
        if (divisions != previousDivisions) {
            previousDivisions = divisions; markerCount.store(0);
            for (auto& marker : sliceMarkers) marker.store(-1.f);
        }
        auto settings = featureSettings();
        if (current->sample && !(current->file.performance == settings))
            service.updatePerformance(current->file.fingerprint, settings, current->performanceVersion);
        auto source = pitchLocked() ? current->sample : nullptr;
        if (cycleSample != source.get()) { cycles.setSource(source); cycleSample = source.get(); }
        cycles.collectRetired();
        std::string error;
        if (cycles.takeError(error)) {
            if (!error.empty() || (!cycleError.empty() && current->error == cycleError)) service.report(error);
            cycleError = std::move(error);
        }
    }
    TCFoundSound() : service(asset::user("TC-Found-Sound/cache"), asset::system("cacert.pem"), asset::user("TC-Found-Sound/settings.json")) {
        config(NUM_PARAMS, NUM_INPUTS, NUM_OUTPUTS, NUM_LIGHTS);
        configParam<FoundBoundQuantity>(START, 0.f, std::nextafter(1.f, 0.f), 0.f, "Sample start", "%", 0, 100);
        configParam<FoundBoundQuantity>(END, std::numeric_limits<float>::epsilon(), 1.f, 1.f, "Sample end", "%", 0, 100);
        configParam(PITCH, -24.f, 24.f, 0.f, "Pitch", " semitones");
        configSwitch(LOOP, 0.f, 1.f, 0.f, "Playback", {"One shot", "Loop"});
        configSwitch(PLAYHEAD_MODE, 0.f, 7.f, 0.f, "Playhead mode", std::vector<std::string>(playModeNames.begin(), playModeNames.end()));
        configSwitch(BROWNIAN_RESET, 0.f, 1.f, 0.f, "Brownian reset", {"Reset at first", "Reset at random"});
        configSwitch(LINK, 0.f, 1.f, 0.f, "Start/end link", {"Unlinked", "Linked"});
        configSwitch(PLAYBACK_MODE, 0.f, 1.f, 0.f, "Pitch control mode", {"Pitch", "Stretch"});
        configParam<FoundStretchQuantity>(STRETCH, -1.f, 1.f, 0.f, "Duration", "%", 2.f, 100.f);
        configSwitch(LOOP_FADE, 0.f, 1.f, 0.f, "Loop fading", {"Edge fade", "Crossfade"});
        configParam(CROSSFADE_TIME, 1.f, 250.f, 2.f, "Crossfade time", " ms");
        configSwitch(PITCH_LOCK, 0.f, 1.f, 0.f, "Pitch lock", {"Off", "On"});
        configSwitch(START_SNAP, 0.f, 2.f, 0.f, "Start snap", {"Zero crossing", "Attack", "Transient"});
        configSwitch(END_SNAP, 0.f, 2.f, 0.f, "End snap", {"Zero crossing", "Attack", "Transient"});
        configParam(GAIN, -12.f, 12.f, 0.f, "Gain", " dB");
        configSwitch(SCATTER_SPEED, 0.f, 2.f, 0.f, "Scatter speed", {"Normal speed", "Half speed", "Quarter speed"});
        for (int cv = 0; cv < 3; ++cv) configParam(GRAIN_ATTENUATION + cv, -1.f, 1.f, 0.f,
            std::string(featureSpecs[GRAIN_SHAPE + cv].name) + " CV attenuverter", "%", 0, 100);
        for (int feature = 0; feature < FEATURE_COUNT; ++feature) {
            const auto& spec = featureSpecs[feature];
            auto* quantity = configParam<FoundFeatureQuantity>(featureParam(feature), spec.low, spec.high, spec.initial,
                spec.name, spec.unit, 0, std::string(spec.unit) == "%" ? 100.f : 1.f);
            quantity->snapEnabled = spec.discrete; quantity->smoothEnabled = !spec.discrete;
        }
        configSwitch(CLOCK_PPQN, 0.f, 3.f, 0.f, "Clock pulses per quarter note", {"1", "2", "4", "24"});
        configSwitch(AUDITION_MODE, 0.f, 1.f, 0.f, "Audition button mode", {"Gate", "Trigger"});
        configInput(TRIGGER, "Sample trigger (up to 8 voices with LOOP and a region of 50 ms or less)");
        configInput(VOCT, "Pitch (1 V/oct; matching polyphonic TRIG channels)");
        configInput(CLOCK, "Playback clock (1, 2, 4 or 24 pulses per quarter note)");
        configInput(RESET, "Playback reset");
        configInput(G_ENV, "Grain envelope (0–10 V)");
        configInput(G_ST, "Grain stereo spread (0–10 V)");
        configInput(G_SS, "Grain scan speed (±10 V = ±4x)");
        configInput(G_DIR, "Grain direction (0–3.33 V follow, 3.33–6.67 V opposite, 6.67–10 V random)");
        configOutput(LEFT, "Left / mono audio"); configOutput(RIGHT, "Right audio");
        for (auto& marker : sliceMarkers) marker.store(-1.f);
        sampleRate = APP->engine->getSampleRate(); sampleTime = sampleRate > 0.f ? APP->engine->getSampleTime() : 3e37f;
        engine.controls.cycleSource = cycles.exchange();
        engine.prepare(sampleRate);
    }
    ~TCFoundSound() override { if (restoreData) json_decref(restoreData); }
    void onSampleRateChange(const SampleRateChangeEvent&) override {
        sampleRate = APP->engine->getSampleRate(); sampleTime = sampleRate > 0.f ? APP->engine->getSampleTime() : 3e37f;
        engine.prepare(sampleRate);
    }
    void action(unsigned kind) {
        if (kind == 3) { auditionCommand.fetch_or(16u); return; }
        if (!kind) ++stopCommand;
        unsigned previous = auditionCommand.load();
        auditionCommand.store(((previous + 32) & ~31u) | kind);
    }
    void process(const ProcessArgs&) override {
        unsigned reset = resetCommand.load();
        if (reset != lastResetCommand) { lastResetCommand = reset; engine.reset(); }
        const Sample* assigned = service.assigned.load();
        if (assigned != service.hazards[0].load()) {
            do { assigned = service.assigned.load(); service.hazards[0].store(assigned); }
            while (service.assigned.load() != assigned);
        }
        bool replaced = engine.input.sample != assigned;
        engine.input.sample = assigned;
        engine.input.triggerChannels = inputs[TRIGGER].getChannels();
        engine.input.pitchChannels = inputs[VOCT].getChannels();
        engine.input.channels[0] = {inputs[TRIGGER].getVoltage(0), inputs[VOCT].getVoltage(0)};
        unsigned command = auditionCommand.load();
        bool grainCv = inputs[G_ENV].isConnected() || inputs[G_ST].isConnected() ||
            inputs[G_SS].isConnected() || inputs[G_DIR].isConnected();
        auto& controls = engine.controls;
        if (!(displayFrames % 32)) controls.performance = featureSettings();
        // Wake before the triggering sample; disconnected CV gets one final update.
        if (!(displayFrames % 32) || replaced || engine.playing() ||
                (engine.auditionAssigned && (engine.auditionPlaying() || engine.auditionHeld)) ||
                ((command & 15u) == 2u && (command & ~16u) != (lastAuditionCommand & ~16u)) ||
                engine.triggerPending() || engine.resetPending(inputs[RESET].getVoltage(0)) || grainCv || previousGrainCv) {
            controls.start = controlledValue(C_START);
            float minimumSpan = assigned && !assigned->left.empty() ? std::min(.0001f, 1.f / assigned->left.size()) : .0001f;
            controls.end = std::max(std::max(std::nextafter(controls.start, 1.f), controls.start + minimumSpan), controlledValue(C_END));
            controls.pitch = params[PITCH].getValue(); controls.stretch = params[PLAYBACK_MODE].getValue() > .5f;
            controls.pitchLock = params[PITCH_LOCK].getValue() > .5f;
            float stretch = params[STRETCH].getValue();
            if (stretch != previousStretch) { controls.duration = std::exp2(stretch); previousStretch = stretch; }
            controls.loop = params[LOOP].getValue() > .5f;
            controls.mode = PlayMode(std::clamp(int(std::round(params[PLAYHEAD_MODE].getValue())), 0, 7));
            controls.brownianRandomStart = params[BROWNIAN_RESET].getValue() > .5f;
            controls.crossfade = params[LOOP_FADE].getValue() > .5f;
            controls.crossfadeMs = params[CROSSFADE_TIME].getValue();
            controls.performance.values[GRAIN_ENABLED] = params[featureParam(GRAIN_ENABLED)].getValue();
            for (int cv = 0; cv < 4; ++cv) {
                bool active = inputs[G_ENV + cv].isConnected();
                float value = params[featureParam(GRAIN_SHAPE + cv)].getValue();
                if (active) {
                    float voltage = inputs[G_ENV + cv].getVoltage(0);
                    if (!std::isfinite(voltage)) voltage = 0.f;
                    float attenuation = cv < 3 ? params[GRAIN_ATTENUATION + cv].getValue() : 1.f;
                    value = cv == 3 ? std::clamp(std::floor(voltage * .3f), 0.f, 2.f) : cv == 2 ?
                        std::clamp(voltage * .4f * attenuation, -4.f, 4.f) : std::clamp(voltage * .1f * attenuation, 0.f, 1.f);
                }
                controls.performance.values[GRAIN_SHAPE + cv] = value;
                if (grainCvActive[cv].load() != active) grainCvActive[cv].store(active);
                if (!(displayFrames % 256)) grainCvValues[cv].store(value);
            }
        }
        previousGrainCv = grainCv;
        if (assigned && controls.loop && engine.input.triggerChannels > 1 && engine.input.pitchChannels > 1 &&
                (engine.polyphonic || (double(controls.end) - controls.start - std::numeric_limits<float>::epsilon()) * assigned->left.size() <= .05 * assigned->rate)) {
            int count = std::min({engine.input.triggerChannels, engine.input.pitchChannels, 8});
            for (int channel = 1; channel < count; ++channel)
                engine.input.channels[channel] = {inputs[TRIGGER].getVoltage(channel), inputs[VOCT].getVoltage(channel)};
        }
        unsigned stop = stopCommand.load();
        if (stop != lastStopCommand) { lastStopCommand = stop; engine.stopAll(); }
        if (command != lastAuditionCommand) {
            if ((command & ~16u) != (lastAuditionCommand & ~16u)) {
                engine.stopAudition();
                int kind = int(command & 15u);
                if (kind == 1 || kind == 2) {
                    const Sample* sample;
                    auto& pointer = kind == 1 ? service.selected : service.assigned;
                    do { sample = pointer.load(); service.hazards[1].store(sample); } while (pointer.load() != sample);
                    engine.startAudition(sample, kind != 1, params[AUDITION_MODE].getValue() < .5f);
                }
            }
            if (command & 16u) engine.releaseAudition();
            lastAuditionCommand = command;
        }
        if ((engine.auditionHeld || engine.auditionPlaying()) &&
                (!engine.auditionAssigned ? service.selected.load() : service.assigned.load()) != service.hazards[1].load()) engine.stopAudition();
        constexpr int resolutions[] = {1, 2, 4, 24};
        float requestedStart = controls.start, requestedEnd = controls.end;
        auto output = engine.tick(inputs[CLOCK].isConnected(), inputs[CLOCK].getVoltage(0),
            resolutions[std::clamp(int(params[CLOCK_PPQN].getValue()), 0, 3)], inputs[RESET].getVoltage(0));
        if (controls.start != requestedStart) params[START].setValue(controls.start);
        if (controls.end != requestedEnd) params[END].setValue(controls.end);
        if (!(displayFrames % 32) && assigned && pitchLocked()) {
            PlayMode mode = availableMode(controls.mode, false);
            cycles.publish(assigned, double(controls.start) * assigned->left.size(), double(controls.end) * assigned->left.size(),
                controls.performance.values[GRAIN_ENABLED] > .5f ? CycleDirection::Forward : mode == PlayMode::Pendulum ?
                    CycleDirection::Pendulum : reversedAudio(mode, false) ? CycleDirection::Reverse : CycleDirection::Forward,
                controls.crossfade, controls.crossfadeMs);
        }
        if (cyclePolyphonic.load() != engine.polyphonic) cyclePolyphonic.store(engine.polyphonic);
        if (!engine.auditionHeld && !engine.auditionPlaying() && service.hazards[1].load()) service.hazards[1].store(nullptr);
        bool manual = engine.auditionPlaying() && (engine.auditionAssigned == showingAssigned.load());
        bool visiblePlaying = manual || (showingAssigned.load() && engine.playing());
        bool stateChanged = playing.load() != visiblePlaying;
        if (!(displayFrames++ % 256) || stateChanged) {
            double position = manual ? engine.auditionPosition() : engine.position();
            const Sample* sample = manual ? service.hazards[1].load() : assigned;
            progress.store(sample && !sample->left.empty() ? float(position / sample->left.size()) : 0.f);
            clockBpm.store(engine.clockConnected && engine.clock.pulses > 1 ? float(engine.clock.bpm) : 0.f);
        }
        if (clockConnected.load() != engine.clockConnected) clockConnected.store(engine.clockConnected);
        if (stateChanged) playing.store(visiblePlaying);
        bool manualActive = engine.auditionHeld || engine.auditionPlaying();
        if (auditioning.load() != manualActive) auditioning.store(manualActive);
        outputs[LEFT].setVoltage(5.f * (outputs[RIGHT].isConnected() ? output[0] : (output[0] + output[1]) * .5f));
        outputs[RIGHT].setVoltage(5.f * output[1]);
    }
    void onReset(const ResetEvent& event) override {
        params[LINK].setValue(0.f); Module::onReset(event); action(0);
        ++resetCommand;
        markerCount.store(0); for (auto& marker : sliceMarkers) marker.store(-1.f);
        if (restoreData) { json_decref(restoreData); restoreData = nullptr; }
        service.clearSample(false); storedFingerprint = "dirty"; storageFailed = false;
    }
    void startRestore() {
        if (!restoreData || restoreStarted || id < 0) return;
        restoreStarted = true;
        SampleFile file;
        file.sound = parseSound(json_object_get(restoreData, "sound"));
        const char* identity = json_string_value(json_object_get(restoreData, "fingerprint"));
        file.fingerprint = identity ? identity : "";
        if (!file.sound.present()) { service.restoreSample({}); return; }
        if (!validFingerprint(file.fingerprint)) { service.report("Invalid saved sample identity"); return; }
        file.original = true; file.performance = featureSettings();
        if (file.sound.local && !embedLocalSamples.load() && !file.sound.localPath.empty()) {
            file.path = file.sound.localPath;
            service.restoreSample(std::move(file)); return;
        }
        file.path = (std::filesystem::path(getPatchStorageDirectory()) / ("sample-" + file.fingerprint + ".audio")).string();
        if (!std::filesystem::is_regular_file(file.path)) {
            const char* working = json_string_value(json_object_get(restoreData,"workingAudio"));
            auto cached = working ? snapshotAudio.find(working) : snapshotAudio.end();
            if (cached != snapshotAudio.end()) { file.path = cached->first; file.cachedFile = cached->second; }
        }
        service.restoreSample(std::move(file));
    }
    void onAdd(const AddEvent&) override { startRestore(); }
    void syncStorage(std::shared_ptr<const View> current = {}) {
        startRestore();
        if (!current) current = service.view();
        if (restoreData && !current->busy) {
            const char* identity = json_string_value(json_object_get(restoreData, "fingerprint"));
            if ((current->sample && identity && current->sample->fingerprint == identity) ||
                    (!current->sample && !parseSound(json_object_get(restoreData,"sound")).present())) {
                json_decref(restoreData); restoreData = nullptr;
            }
        }
        if (id < 0 || restoreData || current->file.fingerprint == storedFingerprint) return;
        if (storageFailed && current->file.fingerprint == failedFingerprint) return;
        try { savePatchSample(createPatchStorageDirectory(), current->file, embedLocalSamples.load()); storedFingerprint = current->file.fingerprint; storageFailed = false; }
        catch (const std::exception& error) { storageFailed = true; failedFingerprint = current->file.fingerprint; service.report(error.what()); }
    }
    json_t* dataToJson() override {
        if (restoreData) return json_deep_copy(restoreData);
        syncPerformance(); syncStorage();
        auto current = service.view();
        json_t* root = json_object();
        json_object_set_new(root, "compactSampleVersion", json_integer(1));
        json_object_set_new(root, "theme", json_integer(theme.load()));
        json_object_set_new(root, "maxFileMinutes", json_integer(service.maxFileMinutes.load()));
        json_object_set_new(root, "filterOverDuration", json_boolean(service.filterOverDuration.load()));
        json_object_set_new(root, "embedLocalSamples", json_boolean(embedLocalSamples.load()));
        json_object_set_new(root, "sound", soundJson(current->file.sound));
        json_object_set_new(root, "fingerprint", json_string(current->file.fingerprint.c_str()));
        if (current->file.cachedFile) {
            snapshotAudio[current->file.path] = current->file.cachedFile;
            json_object_set_new(root,"workingAudio",json_string(current->file.path.c_str()));
        }
        json_t* markers = json_array();
        for (auto& marker : sliceMarkers) json_array_append_new(markers, json_real(marker.load()));
        json_object_set_new(root, "markers", markers); json_object_set_new(root, "markerCount", json_integer(markerCount.load()));
        return root;
    }
    void dataFromJson(json_t* root) override {
        action(0);
        if (restoreData) { json_decref(restoreData); restoreData = nullptr; }
        restoreStarted = false; storedFingerprint.clear(); storageFailed = false;
        if (json_integer_value(json_object_get(root, "compactSampleVersion")) != 1) {
            for (auto* quantity : paramQuantities) if (quantity) quantity->setImmediateValue(quantity->getDefaultValue());
            service.report("Unsupported Compact patch format"); return;
        }
        int value = int(json_integer_value(json_object_get(root, "theme")));
        theme.store(std::clamp(value, 0, int(foundThemes.size()) - 1));
        int minutes = int(json_integer_value(json_object_get(root, "maxFileMinutes")));
        service.maxFileMinutes.store(minutes == 5 || minutes == 10 ? minutes : 1);
        service.filterOverDuration.store(json_is_true(json_object_get(root, "filterOverDuration")));
        embedLocalSamples.store(json_is_true(json_object_get(root, "embedLocalSamples")));
        markerCount.store(int(std::clamp<json_int_t>(json_integer_value(json_object_get(root, "markerCount")), 0, 256)));
        json_t* markers = json_object_get(root, "markers");
        for (int i = 0; i < 257; ++i) {
            auto* point = json_array_get(markers, i);
            double marker = json_is_number(point) ? json_number_value(point) : -1.;
            sliceMarkers[i].store(std::isfinite(marker) && marker >= 0. && marker <= 1. ? float(marker) : -1.f);
        }
        restoreData = json_deep_copy(root);
    }
    void onSave(const SaveEvent&) override {
        bool retrying = storageFailed;
        storageFailed = false;
        syncPerformance(); syncStorage();
        if (retrying && !storageFailed) service.report("");
    }
};

static const FoundTheme& widgetPalette(Widget* widget) {
    auto* panel = widget->getAncestorOfType<ModuleWidget>();
    auto* module = panel ? panel->getModule<TCFoundSound>() : nullptr;
    return module ? module->palette() : foundThemes[0];
}

std::string FoundFeatureQuantity::getDisplayValueString() {
    int feature = (paramId - TCFoundSound::FEATURES) % FEATURE_COUNT;
    if (feature == SLICE_COUNT) return getValue() < .5f ? "OFF" : std::to_string(1 << int(std::round(getValue())));
    if ((feature == SLICE_GRID || feature == GRAIN_GRID)) return gridLabels[std::clamp(int(std::round(getValue())), 0, int(featureSpecs[feature].high))];
    return string::f(feature == GRAIN_SIZE ? "%.0f" : feature == TARGET_BPM || feature == SOURCE_BPM ? "%.1f" : "%.2f", getDisplayValue());
}
void FoundFeatureQuantity::setDisplayValueString(std::string value) {
    int feature = (paramId - TCFoundSound::FEATURES) % FEATURE_COUNT;
    if ((feature == SLICE_GRID || feature == GRAIN_GRID)) {
        for (int i=0;i<=int(featureSpecs[feature].high);++i) if (value==gridLabels[i]) { setValue(float(i)); return; }
        return;
    }
    if (feature == SLICE_COUNT && (value=="OFF" || value=="off")) { setValue(0.f); return; }
    ParamQuantity::setDisplayValueString(value);
}
void FoundFeatureQuantity::setDisplayValue(float value) {
    int feature = (paramId - TCFoundSound::FEATURES) % FEATURE_COUNT;
    if (!std::isfinite(value)) return;
    if (feature == SLICE_COUNT) setValue(value < 2.f ? 0.f : std::clamp(std::round(std::log2(value)), 1.f, 8.f));
    else ParamQuantity::setDisplayValue(value);
}

void FoundBoundQuantity::setValue(float value) {
    if (!module || !std::isfinite(value)) return;
    bool start = paramId == TCFoundSound::START;
    auto* other = module->getParamQuantity(paramId + (start ? 1 : -1));
    auto sample = static_cast<TCFoundSound*>(module)->service.view()->sample;
    int mode = int(module->params[(start ? TCFoundSound::START_SNAP : TCFoundSound::END_SNAP)].getValue());
    if (snapSample != sample.get() || previousSnapMode != mode || !relativeInput) eventTravel = 0.;
    previousSnapMode = mode;
    double movement = double(value) - getValue();
    if (relativeInput) {
        if (snapSample != sample.get()) snapIntent = getValue();
        float begin=std::clamp(static_cast<TCFoundSound*>(module)->controlledValue(C_START),0.f,std::nextafter(1.f,0.f));
        float minimumSpan = sample && !sample->left.empty() ? std::min(.0001f, 1.f / sample->left.size()) : .0001f;
        float end=std::clamp(static_cast<TCFoundSound*>(module)->controlledValue(C_END),std::max(std::nextafter(begin,1.f),begin+minimumSpan),1.f);
        double visibleSpan=std::min(1.f,end+(end-begin)*.02f)-std::max(0.f,begin-(end-begin)*.02f);
        snapIntent += movement * visibleSpan;
    } else snapIntent = value;
    snapSample = sample.get();
    bool linked = module->params[TCFoundSound::LINK].getValue() > .5f;
    float minimumSpan = sample && !sample->left.empty() ? std::min(.0001f, 1.f / sample->left.size()) : .0001f;
    float lower = start ? 0.f : linked ? getValue() - other->getValue() : std::max(other->getValue() + minimumSpan, std::nextafter(other->getValue(), 1.f));
    float upper = start ? (linked ? 1.f - other->getValue() + getValue() : std::min(other->getValue() - minimumSpan, std::nextafter(other->getValue(), 0.f))) : 1.f;
    if (!linked && sample && !sample->left.empty() && sample->rate > 0 &&
            static_cast<TCFoundSound*>(module)->cyclePolyphonic.load() && module->params[TCFoundSound::LOOP].getValue() > .5f) {
        double maximumSpan = .05 * sample->rate / double(sample->left.size());
        if (start) {
            lower = std::max(lower, float(double(other->getValue()) - maximumSpan));
            if (double(other->getValue()) - lower > maximumSpan) lower = std::nextafter(lower, 1.f);
        } else {
            upper = std::min(upper, float(double(other->getValue()) + maximumSpan));
            if (double(upper) - other->getValue() > maximumSpan) upper = std::nextafter(upper, 0.f);
        }
    }
    snapIntent = std::clamp(snapIntent, double(lower), double(upper));
    value = float(snapIntent);
    if (sample && !sample->left.empty()) {
        double count = double(sample->left.size());
        if (relativeInput && mode) {
            if (eventTravel * movement < 0.) eventTravel = 0.;
            eventTravel += movement;
            // Fixed gesture steps let sparse and dense event lists feel the same under the knob.
            value = getValue();
            if (std::abs(eventTravel) >= .001) {
                value = float(sample->nextEventCrossing(value * count, lower * count, upper * count, mode == 2,
                    eventTravel > 0. ? 1 : -1) / count);
                eventTravel = 0.;
            }
            snapIntent = value;
        } else value = float(sample->nearestZeroCrossing(value * count, lower * count, upper * count) / count);
    }
    value = std::clamp(value, lower, upper);
    if (linked) {
        float delta = value - getValue();
        float next = getValue() + delta;
        float otherNext = other->getValue() + delta;
        if (start == (delta >= 0.f)) { other->setImmediateValue(otherNext); setImmediateValue(next); }
        else { setImmediateValue(next); other->setImmediateValue(otherNext); }
    } else {
        setImmediateValue(value);
    }
}

struct FoundThemeChange : history::ModuleAction {
    int before = 0, after = 0;
    void undo() override {
        if (auto* module = dynamic_cast<TCFoundSound*>(APP->engine->getModule(moduleId))) module->theme.store(before);
    }
    void redo() override {
        if (auto* module = dynamic_cast<TCFoundSound*>(APP->engine->getModule(moduleId))) module->theme.store(after);
    }
};

struct FoundSampleChange : history::ModuleAction {
    SampleEdit edit;
    struct ParameterState { int id; float before, after; };
    std::vector<ParameterState> parameters;
    void resetSampleParameters(TCFoundSound* module) {
        module->action(0);
        for (int id = 0; id < TCFoundSound::NUM_PARAMS; ++id) {
            if (id == TCFoundSound::CLOCK_PPQN || id == TCFoundSound::AUDITION_MODE) continue;
            auto* quantity = module->getParamQuantity(id);
            float after = quantity->getDefaultValue();
            if (edit.after.performance.present) {
                if (id >= TCFoundSound::FEATURES && id < TCFoundSound::CLOCK_PPQN) after = edit.after.performance.values[id - TCFoundSound::FEATURES];
                if (id == TCFoundSound::GAIN) after = edit.after.performance.gainDb;
                if (id == TCFoundSound::SCATTER_SPEED) after = float(edit.after.performance.scatterSpeed);
            }
            parameters.push_back({id, quantity->getValue(), after}); quantity->setImmediateValue(after);
        }
        module->markerCount.store(0);
        for (auto& marker : module->sliceMarkers) marker.store(-1.f);
    }
    void undo() override {
        if (auto* module = dynamic_cast<TCFoundSound*>(APP->engine->getModule(moduleId))) {
            module->action(0);
            for (const auto& parameter : parameters) module->getParamQuantity(parameter.id)->setImmediateValue(parameter.before);
            module->service.restoreSample(edit.before);
        }
    }
    void redo() override {
        if (auto* module = dynamic_cast<TCFoundSound*>(APP->engine->getModule(moduleId))) {
            module->action(0);
            for (const auto& parameter : parameters) module->getParamQuantity(parameter.id)->setImmediateValue(parameter.after);
            module->service.restoreSample(edit.after);
        }
    }
};

static void textAt(NVGcontext* vg, int font, float x, float y, float size, const std::string& value, const NVGcolor& color, int align = NVG_ALIGN_LEFT) {
    if (font < 0) return;
    nvgFontFaceId(vg, font); nvgFontSize(vg, size); nvgTextLetterSpacing(vg, 0.f); nvgTextAlign(vg, align | NVG_ALIGN_MIDDLE);
    nvgFillColor(vg, color); nvgText(vg, x, y, value.c_str(), nullptr);
}
static void rect(NVGcontext* vg, float x, float y, float w, float h, float radius, const NVGcolor& color) {
    nvgBeginPath(vg); nvgRoundedRect(vg, x, y, w, h, radius); nvgFillColor(vg, color); nvgFill(vg);
}
static std::string duration(double seconds) {
    if (!std::isfinite(seconds) || seconds < 0.) seconds = 0.;
    int total = int(std::round(std::min(359999., seconds) * 1000.));
    return string::f("%02d:%02d.%03d", total / 60000, total / 1000 % 60, total % 1000);
}
struct FoundBoundField : ui::TextField {
    std::function<void(const std::string&)> apply;
    void step() override { APP->event->setSelectedWidget(this); TextField::step(); }
    void onSelectKey(const SelectKeyEvent& e) override {
        if (e.action == GLFW_PRESS && (e.isKeyCommand(GLFW_KEY_ENTER) || e.isKeyCommand(GLFW_KEY_KP_ENTER))) {
            apply(text);
            if (auto* overlay = getAncestorOfType<ui::MenuOverlay>()) overlay->requestDelete();
            e.consume(this);
        } else TextField::onSelectKey(e);
    }
};
struct FoundKnob : Trimpot {
    int baseParam = -1;
    int svgTheme = 0;
    std::unique_ptr<history::ComplexAction> boundsChange;
    bool unavailable() {
        if (!module) return false;
        auto* found = static_cast<TCFoundSound*>(module);
        return !found->showingAssigned.load() || !found->service.assigned.load();
    }
    FoundKnob() {
        box.size = mm2px(Vec(6.5f, 6.5f));
        fb->box.pos = box.size.minus(fb->box.size).div(2);
    }
    void initParamQuantity() override {
        smooth = paramId >= TCFoundSound::STRETCH || paramId == TCFoundSound::PITCH;
        speed = smooth ? 1.f : .2f;
        forceLinear = !smooth;
        if (getParamQuantity()) getParamQuantity()->smoothEnabled = smooth;
        Trimpot::initParamQuantity();
    }
    void step() override {
        if (module && baseParam == TCFoundSound::PITCH && APP->event->getDraggedWidget() != this) {
            int target = module->params[TCFoundSound::PLAYBACK_MODE].getValue() > .5f &&
                static_cast<TCFoundSound*>(module)->controlledValue(C_GRAIN) < .5f && !static_cast<TCFoundSound*>(module)->pitchLocked() ? TCFoundSound::STRETCH : TCFoundSound::PITCH;
            if (paramId != target) { paramId = target; initParamQuantity(); }
        }
        if (baseParam < 0) baseParam = paramId;
        Trimpot::step();
    }
    void beginBoundsChange() {
        if (!module || boundsChange || paramId >= TCFoundSound::STRETCH || paramId == TCFoundSound::PITCH) return;
        auto* quantity = static_cast<FoundBoundQuantity*>(getParamQuantity());
        quantity->snapIntent = quantity->getValue(); quantity->snapSample = nullptr; quantity->eventTravel = 0.;
        boundsChange = std::make_unique<history::ComplexAction>();
        boundsChange->name = "change playback bounds";
        for (int bound = 0; bound < 2; ++bound) {
            auto* change = new history::ParamChange;
            change->moduleId = module->id;
            change->paramId = bound;
            change->oldValue = module->params[change->paramId].getValue();
            boundsChange->push(change);
        }
    }
    void finishBoundsChange(bool replaceNative) {
        if (!boundsChange) return;
        bool changed = false;
        for (auto* action : boundsChange->actions) {
            auto* change = static_cast<history::ParamChange*>(action);
            change->newValue = module->params[change->paramId].getValue();
            changed |= change->newValue != change->oldValue;
        }
        if (!changed) { boundsChange.reset(); return; }
        auto* start = static_cast<history::ParamChange*>(boundsChange->actions[0]);
        if (start->newValue > start->oldValue) std::swap(boundsChange->actions[0], boundsChange->actions[1]);
        if (replaceNative && APP->history->actionIndex > 0) {
            auto*& last = APP->history->actions[APP->history->actionIndex - 1];
            auto* native = dynamic_cast<history::ParamChange*>(last);
            if (native && native->moduleId == module->id && native->paramId == paramId) {
                delete last; last = boundsChange.release(); return;
            }
        }
        APP->history->push(boundsChange.release());
    }
    void onDragStart(const DragStartEvent& e) override {
        if (unavailable()) { e.consume(nullptr); return; }
        if (e.button == GLFW_MOUSE_BUTTON_LEFT) {
            if (boundsChange) onLeave(LeaveEvent{});
            beginBoundsChange();
        }
        Trimpot::onDragStart(e);
    }
    void onDragEnd(const DragEndEvent& e) override {
        Trimpot::onDragEnd(e);
        if (e.button == GLFW_MOUSE_BUTTON_LEFT) finishBoundsChange(true);
    }
    void onDragMove(const DragMoveEvent& e) override {
        if (unavailable()) { e.consume(nullptr); return; }
        auto* quantity = dynamic_cast<FoundBoundQuantity*>(getParamQuantity());
        if (quantity) quantity->relativeInput = true;
        Trimpot::onDragMove(e);
        if (quantity) quantity->relativeInput = false;
    }
    void onHoverScroll(const HoverScrollEvent& e) override {
        if (unavailable()) { e.consume(nullptr); return; }
        beginBoundsChange();
        auto* quantity = dynamic_cast<FoundBoundQuantity*>(getParamQuantity());
        if (quantity) quantity->relativeInput = true;
        Trimpot::onHoverScroll(e);
        if (quantity) quantity->relativeInput = false;
    }
    void onLeave(const LeaveEvent& e) override {
        Trimpot::onLeave(e); finishBoundsChange(true);
    }
    void onDoubleClick(const DoubleClickEvent& e) override {
        if (unavailable()) { e.consume(nullptr); return; }
        if (paramId >= TCFoundSound::STRETCH || paramId == TCFoundSound::PITCH) { Trimpot::onDoubleClick(e); return; }
        if (!getParamQuantity()) return;
        if (boundsChange) onLeave(LeaveEvent{});
        beginBoundsChange(); getParamQuantity()->reset(); finishBoundsChange(false);
    }
    void onButton(const ButtonEvent& e) override {
        if (unavailable()) { e.consume(nullptr); return; }
        if (module && paramId <= TCFoundSound::END &&
                e.action == GLFW_PRESS && e.button == GLFW_MOUSE_BUTTON_RIGHT && (e.mods & RACK_MOD_MASK) == 0) {
            if (e.pos.minus(box.size.div(2)).norm() > box.size.x * .5f) return;
            if (boundsChange) onLeave(LeaveEvent{});
            destroyTooltip();
            auto* menu = createMenu();
            menu->addChild(createMenuLabel(getParamQuantity()->getString()));
            auto* field = new FoundBoundField;
            field->box.size.x = 100;
            field->text = getParamQuantity()->getDisplayValueString(); field->selectAll();
            field->apply = [this](const std::string& value) {
                beginBoundsChange(); getParamQuantity()->setDisplayValueString(value); finishBoundsChange(false);
            };
            menu->addChild(field);
            menu->addChild(createMenuItem("Initialize", "Double-click", [this] { onDoubleClick(DoubleClickEvent{}); }));
            menu->addChild(createMenuItem("Fine", widget::getKeyCommandName(0, RACK_MOD_CTRL) + " drag", nullptr, true));
            appendContextMenu(menu);
            if (auto* handle = APP->engine->getParamHandle(module->id, paramId))
                menu->addChild(createMenuItem("Unmap", handle->text, [handle] { APP->engine->updateParamHandle(handle, -1, 0); }));
            e.consume(this);
        } else Trimpot::onButton(e);
    }
    void appendContextMenu(ui::Menu* menu) override {
        menu->box.pos = getAbsoluteOffset(box.size.div(2));
        if (unavailable()) return;
        if (paramId == TCFoundSound::GAIN) return;
        if (module && paramId < TCFoundSound::FEATURES && paramId <= TCFoundSound::END) {
            int snapParam = (paramId == TCFoundSound::START ? TCFoundSound::START_SNAP : TCFoundSound::END_SNAP);
            menu->addChild(new ui::MenuSeparator());
            for (int mode = 0; mode < 3; ++mode)
                menu->addChild(createCheckMenuItem(mode == 2 ? "Snap Transient" : mode == 1 ? "Snap Attack" : "Zero crossing", "",
                    [this, snapParam, mode] { return module->params[snapParam].getValue() == mode; },
                    [this, snapParam, mode] {
                        auto* change = new history::ParamChange;
                        change->name = "change marker snapping"; change->moduleId = module->id; change->paramId = snapParam;
                        change->oldValue = module->params[snapParam].getValue(); change->newValue = float(mode);
                        module->getParamQuantity(snapParam)->setImmediateValue(float(mode)); APP->history->push(change);
                    }));
            return;
        }
        if (!module || (paramId < TCFoundSound::STRETCH && paramId != TCFoundSound::PITCH)) return;
        if (static_cast<TCFoundSound*>(module)->controlledValue(C_GRAIN)>.5f) {
            menu->addChild(createMenuLabel("Grain pitch"));
            return;
        }
        menu->addChild(new ui::MenuSeparator());
        menu->addChild(createMenuLabel("Playback mode"));
        for (int mode = 0; mode < 2; ++mode) {
            menu->addChild(createCheckMenuItem(mode ? "STRETCH — duration (%)" : "PITCH — semitones", "",
                [this, mode] { return (module->params[TCFoundSound::PLAYBACK_MODE].getValue() > .5f && !static_cast<TCFoundSound*>(module)->pitchLocked()) == bool(mode); },
                [this, mode] {
                    if (mode && static_cast<TCFoundSound*>(module)->pitchLocked()) return;
                    auto* quantity = module->getParamQuantity(TCFoundSound::PLAYBACK_MODE);
                    if (quantity->getValue() == mode) return;
                    auto* change = new history::ParamChange;
                    change->name = "change playback mode";
                    change->moduleId = module->id; change->paramId = TCFoundSound::PLAYBACK_MODE;
                    change->oldValue = quantity->getValue(); change->newValue = float(mode);
                    quantity->setImmediateValue(float(mode)); APP->history->push(change);
                }, mode && static_cast<TCFoundSound*>(module)->pitchLocked()));
        }
    }
    void draw(const DrawArgs& args) override {
        auto* found = static_cast<TCFoundSound*>(module);
        int currentTheme = found ? found->theme.load() : 0;
        if (svgTheme != currentTheme) {
            sw->setSvg(foundSvg(asset::system("res/ComponentLibrary/Trimpot.svg"), currentTheme, true));
            fb->setDirty(); svgTheme = currentTheme;
        }
        nvgSave(args.vg);
        if (unavailable()) nvgAlpha(args.vg, .45f);
        Trimpot::draw(args);
        float r = box.size.x * .5f;
        nvgBeginPath(args.vg); nvgCircle(args.vg, r, r, r - .25f);
        nvgStrokeColor(args.vg, (found ? found->palette() : foundThemes[0]).color(0x505050)); nvgStrokeWidth(args.vg,.5f); nvgStroke(args.vg);
        nvgRestore(args.vg);
    }
};
struct FoundFeatureKnob : FoundKnob {
    int feature = 0;
    void initParamQuantity() override {
        int actual = (paramId-TCFoundSound::FEATURES)%FEATURE_COUNT;
        smooth = !featureSpecs[actual].discrete; speed = 1.f;
        if (getParamQuantity()) getParamQuantity()->smoothEnabled = smooth;
        Trimpot::initParamQuantity();
    }
    void step() override {
        if (module && APP->event->getDraggedWidget() != this) {
            int target = TCFoundSound::featureParam(feature == GRAIN_DENSITY &&
                module->params[TCFoundSound::featureParam(GRAIN_SYNC)].getValue() > .5f ? GRAIN_GRID : feature);
            if (target != paramId) { paramId = target; initParamQuantity(); }
        }
        Trimpot::step();
    }
    void appendContextMenu(ui::Menu* menu) override;
};
static void changeFeature(TCFoundSound* module, int feature, float value) {
    auto* quantity = module->getParamQuantity(TCFoundSound::featureParam(feature));
    if (!std::isfinite(value) || quantity->getValue()==value) return;
    auto* change = new history::ParamChange;
    change->moduleId = module->id; change->paramId = quantity->paramId;
    change->name = "change " + std::string(featureSpecs[feature].name);
    change->oldValue = quantity->getValue(); quantity->setImmediateValue(value); change->newValue = quantity->getValue();
    APP->history->push(change);
}
void FoundFeatureKnob::appendContextMenu(ui::Menu* menu) {
    menu->box.pos = getAbsoluteOffset(box.size.div(2));
    if (!module || unavailable()) return;
    auto* found = static_cast<TCFoundSound*>(module);
    if (feature == GRAIN_SCATTER) for (int mode=0;mode<3;++mode)
        menu->addChild(createCheckMenuItem(mode==2 ? "Quarter speed" : mode==1 ? "Half speed" : "Normal speed","",
            [found,mode]{return int(found->params[TCFoundSound::SCATTER_SPEED].getValue())==mode;},
            [found,mode]{
                auto* quantity=found->getParamQuantity(TCFoundSound::SCATTER_SPEED);
                if (quantity->getValue()==float(mode)) return;
                auto* change=new history::ParamChange;
                change->name="change scatter speed"; change->moduleId=found->id;
                change->paramId=TCFoundSound::SCATTER_SPEED;
                change->oldValue=quantity->getValue(); quantity->setValue(float(mode)); change->newValue=quantity->getValue();
                APP->history->push(change);
            }));
    if (feature != SLICE_COUNT) return;
    menu->addChild(new ui::MenuSeparator());
    if (auto sample = found->service.view()->sample)
        menu->addChild(createMenuLabel(sample->analysis->ready ?
            string::f("Analysis: %zu attacks / %zu sound changes", sample->analysis->attacks.size(), sample->analysis->changes.size()) : "Analysis unavailable: equal divisions active"));
    menu->addChild(createIndexSubmenuItem("Slice boundaries", {"Equal divisions", "Attacks", "Sound changes", "Beat grid", "Auto: beats and attacks"},
        [found] { return size_t(found->params[TCFoundSound::featureParam(SLICE_METHOD)].getValue()); },
        [found](size_t value) { changeFeature(found,SLICE_METHOD,float(value)); }));
}
static void featureField(ui::Menu* menu, TCFoundSound* module, int feature) {
    auto* quantity = module->getParamQuantity(TCFoundSound::featureParam(feature));
    menu->addChild(createMenuLabel(featureSpecs[feature].name));
    auto* field = new FoundBoundField;
    field->box.size.x = 145;
    field->text = quantity->getDisplayValueString(); field->selectAll();
    field->apply = [module, feature, quantity](const std::string& text) {
        float before = quantity->getValue(); quantity->setDisplayValueString(text);
        float after = quantity->getValue(); quantity->setImmediateValue(before);
        changeFeature(module,feature, after);
    };
    menu->addChild(field);
}
struct FoundGrainDirectionItem : ui::MenuItem {
    TCFoundSound* module = nullptr;
        void step() override {
        disabled = module && module->grainCvActive[3].load();
        ui::MenuItem::step();
    }
};
struct FoundFeatureSlider : ui::Slider {
    TCFoundSound* module = nullptr;
    int feature = -1;
    void step() override {
        if (module && feature >= GRAIN_SHAPE && feature <= GRAIN_SCAN && !dragging)
            quantity = module->getParamQuantity(module->grainCvActive[feature-GRAIN_SHAPE].load() ?
                TCFoundSound::GRAIN_ATTENUATION + feature-GRAIN_SHAPE : TCFoundSound::featureParam(feature));
        ui::Slider::step();
    }
    bool dragging = false;
    float before = 0.f;
    void onDragStart(const DragStartEvent& e) override {
        if (e.button == GLFW_MOUSE_BUTTON_LEFT && quantity) { before = quantity->getValue(); dragging = true; }
        ui::Slider::onDragStart(e);
    }
    void onDragEnd(const DragEndEvent& e) override {
        ui::Slider::onDragEnd(e);
        dragging = false;
        auto* param = dynamic_cast<ParamQuantity*>(quantity);
        if (e.button != GLFW_MOUSE_BUTTON_LEFT || !param || param->getValue() == before) return;
        auto* change = new history::ParamChange;
        change->moduleId = param->module->id; change->paramId = param->paramId;
        change->name = "change " + param->name;
        change->oldValue = before; change->newValue = param->getValue();
        APP->history->push(change);
    }
    void onDoubleClick(const DoubleClickEvent&) override {
        auto* param = dynamic_cast<ParamQuantity*>(quantity);
        if (!param) return;
        if (param->paramId >= TCFoundSound::GRAIN_ATTENUATION) {
            auto* change = new history::ParamChange;
            change->moduleId = param->module->id; change->paramId = param->paramId;
            change->name = "reset " + param->name;
            change->oldValue = param->getValue(); change->newValue = param->getDefaultValue();
            param->setImmediateValue(change->newValue); APP->history->push(change); return;
        }
        changeFeature(static_cast<TCFoundSound*>(param->module),
            (param->paramId - TCFoundSound::FEATURES) % FEATURE_COUNT, param->getDefaultValue());
    }
};
struct FoundValueDisplay : OpaqueWidget {
    TCFoundSound* module = nullptr;
    int paramId = -1, feature = -1;
    FoundValueDisplay() { box.size = mm2px(Vec(11.f,3.f)); }
    void drawLayer(const DrawArgs& args, int layer) override {
        if (layer != 1) { OpaqueWidget::drawLayer(args,layer); return; }
        const auto& theme = module ? module->palette() : foundThemes[0];
        nvgBeginPath(args.vg); nvgRoundedRect(args.vg,0,0,box.size.x,box.size.y,1.5f);
        nvgFillColor(args.vg,nvgRGB(26,26,26)); nvgFill(args.vg);
        nvgStrokePaint(args.vg,nvgLinearGradient(args.vg,0,0,0,box.size.y,theme.color(0x8a6020,179),theme.color(0xe6b060,179)));
        nvgStrokeWidth(args.vg,.5f); nvgStroke(args.vg);
        if (!module || (paramId < 0 && feature < 0)) return;
                bool stretch = paramId == TCFoundSound::PITCH && module->params[TCFoundSound::PLAYBACK_MODE].getValue() > .5f && static_cast<TCFoundSound*>(module)->controlledValue(C_GRAIN) < .5f && !static_cast<TCFoundSound*>(module)->pitchLocked();
        auto* quantity = module->getParamQuantity(feature >= 0 ? TCFoundSound::featureParam(feature==GRAIN_DENSITY && module->params[TCFoundSound::featureParam(GRAIN_SYNC)].getValue()>.5f ? GRAIN_GRID : feature) : stretch ? TCFoundSound::STRETCH : paramId == TCFoundSound::GAIN ? TCFoundSound::GAIN : paramId);
        if (!quantity) return;
        auto font = APP->window->loadFont(asset::plugin(pluginInstance,"res/fonts/Sono/static/Sono-Bold.ttf"));
        if (!font) return;
        if (feature >= GRAIN_SHAPE && feature <= GRAIN_DIRECTION) {
            int cv = feature-GRAIN_SHAPE;
            float value = module->grainCvActive[cv].load() ? module->grainCvValues[cv].load() : quantity->getValue();
            const char* directions[] = {"FOLLOW", "OPPOS", "RND"};
            textAt(args.vg,font->handle,box.size.x*.5f,box.size.y*.5f,7.f,
                cv == 3 ? std::string(directions[std::clamp(int(value),0,2)]) :
                cv == 2 ? string::f("%+.2fx",value) : string::f("%.1f%%",value*100.f),theme.color(0xffb000),NVG_ALIGN_CENTER);
            return;
        }
        textAt(args.vg,font->handle,box.size.x*.5f,box.size.y*.5f,7.f,
            feature == TARGET_BPM && module->clockConnected.load() ?
                (module->clockBpm.load()>0.f ? string::f("%.1f",module->clockBpm.load()) : "WAIT") : feature >= 0 ? quantity->getDisplayValueString() : string::f(paramId == TCFoundSound::GAIN ? "%+.1fdB" : stretch ? "%.1f%%" : paramId == TCFoundSound::PITCH ? "%+.1fst" : "%.2f%%",quantity->getDisplayValue()),theme.color(0xffb000),NVG_ALIGN_CENTER);
    }
};
struct FoundTempoDisplay : FoundValueDisplay {
    void onButton(const ButtonEvent& e) override {
        if (module && e.action == GLFW_PRESS && e.button == GLFW_MOUSE_BUTTON_LEFT) {
            auto* menu = createMenu();
            featureField(menu, module, TARGET_BPM); e.consume(this);
            menu->box.pos = getAbsoluteOffset(box.size.div(2));
        } else OpaqueWidget::onButton(e);
    }
};
struct FoundAmberLight : GrayModuleLightWidget {
    FoundAmberLight() { addBaseColor(nvgRGB(255,192,80)); }
    void drawHalo(const DrawArgs& args) override {
        nvgSave(args.vg);
        nvgAlpha(args.vg, .5f);
        GrayModuleLightWidget::drawHalo(args);
        nvgRestore(args.vg);
    }
    void step() override {
        baseColors[0] = (module ? static_cast<TCFoundSound*>(module)->palette() : foundThemes[0]).color(0xffc050);
        GrayModuleLightWidget::step();
        if (!module) setBrightnesses({0.f});
    }
};
struct StartEndLinkLight : FoundAmberLight {
    ParamWidget* button = nullptr;
    StartEndLinkLight() { baseColors[0] = nvgRGB(255,211,133); box.size = mm2px(Vec(1.2f,1.2f)); }
    void step() override {
        FoundAmberLight::step();
        baseColors[0] = (button && button->module ? static_cast<TCFoundSound*>(button->module)->palette() : foundThemes[0]).color(0xffd385);
        setBrightnesses({button && button->getParamQuantity() ? button->getParamQuantity()->getValue() : 0.f});
    }
};
struct FoundLinkButton : LEDButton {
    void appendContextMenu(ui::Menu* menu) override {
        menu->box.pos = getAbsoluteOffset(box.size.div(2));
    }
    FoundLinkButton() {
        momentary = false; latch = true;
        sw->box.size = mm2px(Vec(3.386667f,3.386667f));
        fb->removeChild(sw);
        auto* transform = new TransformWidget;
        transform->addChild(sw); transform->scale(Vec(.555568f,.555556f)); transform->box.size = sw->box.size;
        fb->addChild(transform); box.size = sw->box.size; shadow->box.size = sw->box.size;
        auto* light = createWidgetCentered<StartEndLinkLight>(mm2px(Vec(1.693333f,1.693333f)));
        light->button = this; addChild(light);
    }

};
struct FoundControlMenu : ui::Menu {
    void draw(const DrawArgs& args) override {
        NVGcolor background = bndGetTheme()->menuTheme.innerColor;
        background.a = 1.f;
        nvgBeginPath(args.vg); nvgRect(args.vg,0,0,box.size.x,box.size.y);
        nvgFillColor(args.vg,background); nvgFill(args.vg);
        ui::Menu::draw(args);
    }
};
struct FoundButton : widget::OpaqueWidget {
    std::string label;
    std::function<void()> click;
    std::function<void()> release;
    std::function<void(ui::Menu*)> contextMenu;
    std::function<bool()> active;
    std::function<bool()> disabled;
    std::function<bool()> clickDisabled;
    std::function<float()> illumination;
    bool amber = false;
    bool rubber = false;
    bool darkRubber = false;
    bool pressed = false;
    float pressure = 0.f, pressureFrom = 0.f;
    double pressureTime = 0.;
    std::function<std::string()> displayLabel;
    std::function<std::string()> tip;
    ui::Tooltip* tooltip = nullptr;
    FoundButton() = default;
    FoundButton(const FoundButton&) = delete;
    FoundButton& operator=(const FoundButton&) = delete;
    ~FoundButton() override {
        if (tooltip) { tooltip->parent->removeChild(tooltip); delete tooltip; }
    }
    void step() override {
        if (rubber && (pressed || pressure > 0.f)) {
            if (disabled && disabled()) { pressed = false; pressure = 0.f; }
            else {
                float progress = std::clamp(float((system::getTime() - pressureTime) / (pressed ? .045 : .110)), 0.f, 1.f);
                pressure = pressureFrom + ((pressed ? 1.f : 0.f) - pressureFrom) * (1.f - std::pow(1.f - progress, 3.f));
            }
        }
        OpaqueWidget::step();
    }
    void onEnter(const EnterEvent& e) override {
        OpaqueWidget::onEnter(e);
        if (settings::tooltips && tip && !tooltip) {
            tooltip = new ui::Tooltip(); tooltip->text = tip(); APP->scene->addChild(tooltip);
        }
    }
    void onLeave(const LeaveEvent& e) override {
        if (tooltip) { tooltip->parent->removeChild(tooltip); delete tooltip; tooltip = nullptr; }
        OpaqueWidget::onLeave(e);
    }
    void draw(const DrawArgs& args) override {
        const auto& theme = widgetPalette(this);
        bool unavailable = (disabled && disabled()) || (clickDisabled && clickDisabled());
        float light = unavailable ? 0.f : illumination ? std::clamp(illumination(), 0.f, 1.f) : active && active() ? 1.f : 0.f;
        if (darkRubber && !unavailable) light=std::max(light,pressure);
        if (rubber && darkRubber) {
            rect(args.vg,0,0,box.size.x,box.size.y,1.4f,
                nvgLerpRGBA(nvgRGB(45,45,45),theme.color(0xffc050),light*.22f));
            for (int band=0;band<2;++band) {
                nvgSave(args.vg);
                nvgIntersectScissor(args.vg,0,band ? box.size.y*.4f : 0,box.size.x,box.size.y*(band ? .6f : .4f));
                nvgBeginPath(args.vg); nvgRoundedRect(args.vg,0,0,box.size.x,box.size.y,1.4f);
                nvgFillPaint(args.vg,nvgLinearGradient(args.vg,0,band ? box.size.y*.4f : 0,0,band ? box.size.y : box.size.y*.4f,
                    band ? nvgRGBAf(0,0,0,0) : nvgRGBAf(1,1,1,.055f),
                    band ? nvgRGBAf(0,0,0,.12f) : nvgRGBAf(1,1,1,0)));
                nvgFill(args.vg); nvgRestore(args.vg);
            }
        } else if (rubber) {
            rect(args.vg,0,0,box.size.x,box.size.y,1.4f,
                nvgLerpRGBA(unavailable ? nvgRGB(55,55,55) : nvgRGB(128,128,128),theme.color(amber ? 0xffb000 : 0xffd385),light));
            for (int edge = 0; edge < 4; ++edge) {
                float w = edge % 2 ? box.size.y : box.size.x;
                float h = edge % 2 ? box.size.x : box.size.y;
                nvgSave(args.vg); nvgTranslate(args.vg,box.size.x*.5f,box.size.y*.5f);
                nvgRotate(args.vg,edge*1.570796327f);
                nvgBeginPath(args.vg);
                nvgMoveTo(args.vg,-w*.5f+std::min(w,h)*(.30f-.04f*light),-h*.5f+std::min(w,h)*(.30f-.04f*light));
                nvgLineTo(args.vg,-w*.5f+.4100505f,-h*.5f+.4100505f);
                nvgArc(args.vg,-w*.5f+1.4f,-h*.5f+1.4f,1.4f,-2.35619449f,-1.570796327f,NVG_CW);
                nvgLineTo(args.vg,w*.5f-1.4f,-h*.5f);
                nvgArc(args.vg,w*.5f-1.4f,-h*.5f+1.4f,1.4f,-1.570796327f,-.785398163f,NVG_CW);
                nvgLineTo(args.vg,w*.5f-std::min(w,h)*(.30f-.04f*light),-h*.5f+std::min(w,h)*(.30f-.04f*light));
                nvgClosePath(args.vg);
                nvgFillPaint(args.vg,nvgLinearGradient(args.vg,0,-h*.5f+std::min(w,h)*(.30f-.04f*light),0,-h*.5f,
                    nvgLerpRGBA(unavailable ? nvgRGB(55,55,55) : nvgRGB(128,128,128),theme.color(amber ? 0xffb000 : 0xffd385),light),
                    nvgLerpRGBA(nvgLerpRGBA(unavailable ? nvgRGB(52,52,52) : nvgRGB(102,102,102),theme.color(amber ? 0xcc8d00 : 0xffc050),light),nvgRGB(26,26,26),.25f)));
                nvgFill(args.vg); nvgRestore(args.vg);
            }
        } else {
            rect(args.vg, 0, 0, box.size.x, box.size.y, 1.4f, unavailable ? nvgRGB(29,29,29) : amber ? theme.color(0xffc050) : nvgLerpRGBA(theme.color(0x22241e),theme.color(0x3b311e),light));
        }
        if (rubber && !unavailable && pressure > 0.f) {
            for (int band = 0; band < 2; ++band) {
                float top = .3f + (box.size.y - .6f) * (band ? (darkRubber ? .4f : .35f) : 0.f);
                float bottom = .3f + (box.size.y - .6f) * (darkRubber ? (band ? 1.f : .4f) : (band ? .85f : .35f));
                nvgSave(args.vg);
                nvgIntersectScissor(args.vg,.3f,top,box.size.x-.6f,band ? box.size.y-.3f-top : bottom-top);
                nvgBeginPath(args.vg); nvgRoundedRect(args.vg,.3f,.3f,box.size.x-.6f,box.size.y-.6f,1.1f);
                nvgFillPaint(args.vg,nvgLinearGradient(args.vg,0,top,0,bottom,
                    nvgRGBAf(0,0,0,(darkRubber ? (band ? .06f : .28f) : (band ? .16f : .52f))*pressure),
                    nvgRGBAf(0,0,0,(darkRubber ? .06f : (band ? .09f : .16f))*pressure)));
                nvgFill(args.vg); nvgRestore(args.vg);
            }
            nvgSave(args.vg);
            nvgIntersectScissor(args.vg,.3f,box.size.y-.75f,box.size.x-.6f,.45f);
            rect(args.vg,.3f,.3f,box.size.x-.6f,box.size.y-.6f,1.1f,nvgRGBAf(1,1,1,(darkRubber ? .09f : .16f)*pressure));
            nvgRestore(args.vg);
        }
        nvgBeginPath(args.vg); nvgRoundedRect(args.vg, .3f, .3f, box.size.x-.6f, box.size.y-.6f, 1.4f);
        nvgStrokeColor(args.vg, unavailable ? nvgRGB(45,45,45) : rubber ? theme.color(0x1a1a1a) : amber ? theme.color(0xffda85) : nvgLerpRGBA(theme.color(0x343a34),theme.color(0x75613b),light)); nvgStrokeWidth(args.vg,.5f); nvgStroke(args.vg);
        auto font = APP->window->loadFont(asset::plugin(pluginInstance,"res/fonts/Sono/static/Sono_Proportional-Medium.ttf"));
        textAt(args.vg, font ? font->handle : -1, box.size.x/2, box.size.y/2+(rubber && !unavailable ? .5f*pressure : 0.f), 5.5f, displayLabel ? displayLabel() : label, unavailable ? nvgRGB(105,105,105) : darkRubber ? nvgLerpRGBA(nvgRGB(210,207,199),nvgRGB(225,218,195),light) : rubber ? theme.color(0x1a1a1a) : amber ? theme.color(0x221d12) : nvgLerpRGBA(theme.color(0xe1dac3),theme.color(0xffc050),light), NVG_ALIGN_CENTER);
        OpaqueWidget::draw(args);
    }
    void drawLayer(const DrawArgs& args, int layer) override {
        const auto& theme = widgetPalette(this);
        float light = disabled && disabled() ? 0.f : illumination ? std::clamp(illumination(), 0.f, 1.f) : active && active() ? 1.f : 0.f;
        if (darkRubber && !(disabled && disabled())) light=std::max(light,pressure);
        if (layer == 1 && rubber && light > 0.f) {
            if (!args.fb && settings::haloBrightness > 0.f) {
                nvgSave(args.vg);
                nvgAlpha(args.vg,light*std::clamp(settings::haloBrightness,0.f,1.f));
                nvgIntersectScissor(args.vg,-1.75f,-1.75f,box.size.x+3.5f,box.size.y+3.5f);
                nvgBeginPath(args.vg); nvgRect(args.vg,-1.75f,-1.75f,box.size.x+3.5f,box.size.y+3.5f);
                for (int halo = 0; halo < 2; ++halo) {
                    nvgFillPaint(args.vg,nvgBoxGradient(args.vg,0,0,box.size.x,box.size.y,1.4f,halo?1.5f:3.5f,
                        theme.color(amber ? 0xffb000 : 0xffc050,halo?56:48),
                        theme.color(amber ? 0xffb000 : 0xffc050,0)));
                    nvgFill(args.vg);
                }
                nvgRestore(args.vg);
            }
            draw(args);
        }
        OpaqueWidget::drawLayer(args,layer);
    }
    void onButton(const ButtonEvent& e) override {
        if (disabled && disabled()) { e.consume(this); return; }
        if (e.button == GLFW_MOUSE_BUTTON_LEFT && e.action == GLFW_PRESS) {
            if (clickDisabled && clickDisabled()) { e.consume(this); return; }
            if (rubber) { pressed = true; pressureFrom = pressure; pressureTime = system::getTime(); }
            if (click) click();
            e.consume(this);
        }
        else if (e.button == GLFW_MOUSE_BUTTON_RIGHT && e.action == GLFW_PRESS && contextMenu) {
            auto* menu = createMenu<FoundControlMenu>();
            menu->box.pos = getAbsoluteOffset(box.size.div(2));
            contextMenu(menu); e.consume(this);
        }
        else OpaqueWidget::onButton(e);
    }
    void onDragEnd(const DragEndEvent& e) override {
        if (e.button == GLFW_MOUSE_BUTTON_LEFT) {
            if (rubber) { pressed = false; pressureFrom = pressure; pressureTime = system::getTime(); }
            if (release) release();
        }
        OpaqueWidget::onDragEnd(e);
    }
};
struct FoundVoiceStatus : FoundButton {
    TCFoundSound* module = nullptr;
    FoundVoiceStatus() {
        tip = [this] {
            return "Polyphony active. Up to 8 matching TRIG/V/OCT channels. Loop region limited to 50 ms.";
        };
    }
    void step() override {
        visible = module && module->cyclePolyphonic.load() && module->showingAssigned.load() && module->service.assigned.load();
        if (tooltip) tooltip->text = tip();
        FoundButton::step();
    }
    void draw(const DrawArgs&) override {}
    void drawLayer(const DrawArgs&, int) override {}
    void onButton(const ButtonEvent& e) override { widget::Widget::onButton(e); }
};
struct FoundAuditionButton : FoundButton {
    TCFoundSound* module = nullptr;
    void appendContextMenu(ui::Menu* menu) {
        if (!module) return;
        for (int mode = 0; mode < 2; ++mode) {
            menu->addChild(createCheckMenuItem(mode ? "Trigger" : "Gate", "",
                [this, mode] { return (module->params[TCFoundSound::AUDITION_MODE].getValue() > .5f) == bool(mode); },
                [this, mode] {
                    auto* quantity = module->getParamQuantity(TCFoundSound::AUDITION_MODE);
                    if (quantity->getValue() == mode) return;
                    auto* change = new history::ParamChange;
                    change->name = "change audition button mode";
                    change->moduleId = module->id; change->paramId = TCFoundSound::AUDITION_MODE;
                    change->oldValue = quantity->getValue(); change->newValue = float(mode);
                    quantity->setImmediateValue(float(mode)); APP->history->push(change);
                }));
        }
    }
    void onButton(const ButtonEvent& e) override {
        if (module && e.button == GLFW_MOUSE_BUTTON_RIGHT && e.action == GLFW_PRESS) {
            auto* menu = createMenu(); menu->box.pos = getAbsoluteOffset(box.size.div(2));
            appendContextMenu(menu); e.consume(this);
        } else FoundButton::onButton(e);
    }
};
struct FoundDirectionButton : FoundButton {
    TCFoundSound* module = nullptr;
    FoundDirectionButton() {
        rubber = amber = true;
        disabled = [this] { return !module || !module->service.assigned.load(); };
        active = [this] { return !disabled(); };
        tip = [] { return "Playhead mode"; };
        displayLabel = [this] {
            std::string text = playModeNames[module ? int(module->controlledValue(C_DIRECTION)) : 0];
            std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return char(std::toupper(c)); });
            return text;
        };
        click = [this] {
            bool sliced = module->params[TCFoundSound::featureParam(SLICE_COUNT)].getValue() >= 1.f;
            unsigned mode = unsigned(module->controlledValue(C_DIRECTION));
            do { mode = (mode + 1u) % playModeNames.size(); } while (availableMode(PlayMode(mode), sliced) != PlayMode(mode));
            setMode(int(mode));
        };
        contextMenu = [this](ui::Menu* menu) {
            bool sliced = module->params[TCFoundSound::featureParam(SLICE_COUNT)].getValue() >= 1.f;
            for (int mode = 0; mode <= int(PlayMode::Random); ++mode) {
                if (mode == int(PlayMode::Brownian)) {
                    menu->addChild(createSubmenuItem("Brownian", CHECKMARK(sliced && module->params[TCFoundSound::PLAYHEAD_MODE].getValue() == mode),
                        [this](ui::Menu* child) {
                            for (int reset = 0; reset < 2; ++reset)
                                child->addChild(createCheckMenuItem(reset ? "Reset at random" : "Reset at first", "",
                                    [this, reset] { return (module->params[TCFoundSound::BROWNIAN_RESET].getValue() > .5f) == bool(reset); },
                                    [this, reset] { setMode(int(PlayMode::Brownian), reset); }));
                        }, !sliced));
                } else if (mode == int(PlayMode::Random)) {
                    menu->addChild(createSubmenuItem("Random", CHECKMARK(sliced && module->params[TCFoundSound::PLAYHEAD_MODE].getValue() >= mode),
                        [this](ui::Menu* child) {
                            for (int randomMode = int(PlayMode::Random); randomMode <= int(PlayMode::ReverseRandom); ++randomMode)
                                child->addChild(createCheckMenuItem(playModeNames[randomMode], "",
                                    [this, randomMode] { return module->params[TCFoundSound::PLAYHEAD_MODE].getValue() == randomMode; },
                                    [this, randomMode] { setMode(randomMode); }));
                        }, !sliced));
                } else menu->addChild(createCheckMenuItem(playModeNames[mode], "",
                    [this, mode] { return int(module->controlledValue(C_DIRECTION)) == mode; },
                    [this, mode] { setMode(mode); }, availableMode(PlayMode(mode), sliced) != PlayMode(mode)));
            }
        };
    }
    void setMode(int mode, int reset = -1) {
        auto* changes = new history::ComplexAction;
        changes->name = reset < 0 ? "change playhead mode" : "change Brownian reset";
        for (int param : {TCFoundSound::PLAYHEAD_MODE, TCFoundSound::BROWNIAN_RESET}) {
            if (param == TCFoundSound::BROWNIAN_RESET && reset < 0) continue;
            float value = param == TCFoundSound::PLAYHEAD_MODE ? float(mode) : float(reset);
            auto* quantity = module->getParamQuantity(param);
            if (quantity->getValue() == value) continue;
            auto* change = new history::ParamChange;
            change->name = changes->name; change->moduleId = module->id; change->paramId = param;
            change->oldValue = quantity->getValue(); quantity->setValue(value); change->newValue = quantity->getValue();
            changes->push(change);
        }
        if (changes->actions.empty()) delete changes;
        else APP->history->push(changes);
    }
};
struct FoundReturnButton : FoundButton {
    std::function<bool()> shown;
    int direction = 0;
    void step() override {
        visible = shown && shown();
        FoundButton::step();
    }
    void draw(const DrawArgs& args) override {
        const auto& theme = widgetPalette(this);
        bool unavailable = disabled && disabled();
        nvgBeginPath(args.vg); nvgRoundedRect(args.vg,.25f,.25f,box.size.x-.5f,box.size.y-.5f,1.2f);
        nvgFillPaint(args.vg,nvgLinearGradient(args.vg,0,0,0,box.size.y,pressed ? nvgRGB(20,26,18) : nvgRGB(40,43,35),nvgRGB(25,30,23)));
        nvgFill(args.vg); nvgStrokeColor(args.vg,unavailable ? nvgRGB(60,64,56) : theme.color(0x99a489,140)); nvgStrokeWidth(args.vg,.5f); nvgStroke(args.vg);
        nvgSave(args.vg);
        if (direction > 0) { nvgTranslate(args.vg,box.size.x,0); nvgScale(args.vg,-1.f,1.f); }
        if (pressed && !unavailable) nvgTranslate(args.vg,0,.3f);
        nvgBeginPath(args.vg); nvgMoveTo(args.vg,4.2f,1.8375f); nvgLineTo(args.vg,2.5375f,3.5f); nvgLineTo(args.vg,4.2f,5.1625f);
        nvgStrokeColor(args.vg,unavailable ? nvgRGB(83,83,83) : theme.color(0xffc050)); nvgStrokeWidth(args.vg,.65625f); nvgLineCap(args.vg,NVG_ROUND); nvgLineJoin(args.vg,NVG_ROUND); nvgStroke(args.vg);
        nvgRestore(args.vg);
    }
};
struct FoundSearch : ui::TextField {
    std::function<void()> submit;
    float scroll = 0.f;
    bool clearable = false;
    void onAction(const ActionEvent&) override { if (submit) submit(); }
    void onButton(const ButtonEvent& e) override {
        if (clearable && !text.empty() && e.button == GLFW_MOUSE_BUTTON_LEFT && e.action == GLFW_PRESS &&
                e.pos.x >= box.size.x - 12.f && e.pos.x <= box.size.x - 2.f) {
            setText(""); cursor = selection = 0; scroll = 0.f;
            APP->event->setSelectedWidget(this); e.consume(this);
        } else TextField::onButton(e);
    }
    void draw(const DrawArgs& args) override {
        const auto& theme = widgetPalette(this);
        auto font = APP->window->loadFont(clearable ? asset::system("res/fonts/ShareTechMono-Regular.ttf") :
            asset::plugin(pluginInstance,"res/fonts/Sono/static/Sono_Proportional-Medium.ttf"));
        if (!font) return;
        auto* vg=args.vg;
        nvgBeginPath(vg);nvgRoundedRect(vg,.25f,.25f,box.size.x-.5f,box.size.y-.5f,1.5f);
        nvgFillPaint(vg,nvgLinearGradient(vg,0,0,0,box.size.y,nvgRGB(40,43,35),nvgRGB(25,30,23)));nvgFill(vg);
        nvgStrokeColor(vg,theme.color(0x454b42));nvgStrokeWidth(vg,.5f);nvgStroke(vg);
        nvgSave(vg); nvgIntersectScissor(vg,2,1,box.size.x-4-(clearable && !text.empty() ? 12.f : 0.f),box.size.y-2);
        nvgFontFaceId(vg,font->handle);nvgFontSize(vg,7.f);nvgTextAlign(vg,NVG_ALIGN_LEFT|NVG_ALIGN_MIDDLE);
        std::string shown=password ? std::string(string::UTF8Length(text),'*') : text;
        int caret=password ? int(string::UTF8CodepointIndex(text,size_t(std::clamp(cursor,0,int(text.size()))))) : std::clamp(cursor,0,int(shown.size()));
        float caretX=nvgTextBounds(vg,0,0,shown.c_str(),shown.c_str()+caret,nullptr);
        bool focused=APP->event->selectedWidget==this;
        scroll=std::max(0.f,caretX-box.size.x+9.f+(clearable && !text.empty() ? 12.f : 0.f));
        if(focused&&cursor!=selection){
            int other=password ? int(string::UTF8CodepointIndex(text,size_t(std::clamp(selection,0,int(text.size()))))) : std::clamp(selection,0,int(shown.size()));
            float otherX=nvgTextBounds(vg,0,0,shown.c_str(),shown.c_str()+other,nullptr);
            rect(vg,4+std::min(caretX,otherX)-scroll,2,std::abs(caretX-otherX),box.size.y-4,0,nvgRGB(89,76,40));
        }
        textAt(vg,font->handle,4-scroll,box.size.y/2,7,shown.empty() ? (clearable && focused ? "" : placeholder) : shown,
            theme.color(shown.empty()?0x829074:0xe5ead9,clearable && shown.empty() ? 128 : 255));
        if(focused){nvgBeginPath(vg);nvgMoveTo(vg,4+caretX-scroll,3);nvgLineTo(vg,4+caretX-scroll,box.size.y-3);nvgStrokeColor(vg,theme.color(0xffc050));nvgStrokeWidth(vg,.7f);nvgStroke(vg);}
        nvgRestore(vg);
        if (clearable && !text.empty()) {
            nvgBeginPath(vg); nvgMoveTo(vg,box.size.x-9.f,3.f); nvgLineTo(vg,box.size.x-5.f,7.f);
            nvgMoveTo(vg,box.size.x-5.f,3.f); nvgLineTo(vg,box.size.x-9.f,7.f);
            nvgStrokeColor(vg,theme.color(0x99a489)); nvgStrokeWidth(vg,.8f); nvgLineCap(vg,NVG_ROUND); nvgStroke(vg);
        }
    }
    int getTextPosition(math::Vec mouse) override {
        auto font=APP->window->loadFont(clearable ? asset::system("res/fonts/ShareTechMono-Regular.ttf") :
            asset::plugin(pluginInstance,"res/fonts/Sono/static/Sono_Proportional-Medium.ttf"));
        if(!font)return 0;
        auto* vg=APP->window->vg;nvgSave(vg);nvgFontFaceId(vg,font->handle);nvgFontSize(vg,7);nvgTextAlign(vg,NVG_ALIGN_LEFT|NVG_ALIGN_MIDDLE);
        std::string shown=password?std::string(string::UTF8Length(text),'*'):text;
        std::vector<NVGglyphPosition> glyphs(shown.size()+1);
        int count=nvgTextGlyphPositions(vg,4-scroll,0,shown.c_str(),nullptr,glyphs.data(),int(glyphs.size()));
        int position=int(text.size());
        for(int i=0;i<count;++i){if(mouse.x<(glyphs[i].minx+glyphs[i].maxx)*.5f){
            if(password){int character=0;position=0;while(position<int(text.size())&&character<i){++position;while(position<int(text.size())&&(static_cast<unsigned char>(text[position])&0xc0)==0x80)++position;++character;}}
            else position=int(glyphs[i].str-shown.c_str());
            break;
        }}
        nvgRestore(vg);return position;
    }
};
struct FoundLogo : TCLogoWidget {
    explicit FoundLogo(Module* module, Style style = WIDE) : TCLogoWidget(style, module) {}
    void draw(const DrawArgs&) override {}
    void drawLayer(const DrawArgs& args, int layer) override {
        if (layer != 1) return;
        // Rack's CPU meter covers branding drawn on layer zero.
        nvgSave(args.vg); nvgTextLetterSpacing(args.vg, 0.f);
        TCLogoWidget::draw(args);
        nvgRestore(args.vg);
    }
};
struct FoundMarkerChange : history::ModuleAction {
    PerformanceSettings before, after;
    void apply(const PerformanceSettings& settings) {
        if (auto* module = dynamic_cast<TCFoundSound*>(APP->engine->getModule(moduleId))) {
            module->markerCount.store(0);
            for (int i = 0; i < 257; ++i) module->sliceMarkers[i].store(settings.markers[i]);
            module->markerCount.store(settings.markerCount);
        }
    }
    void undo() override { apply(before); }
    void redo() override { apply(after); }
};
struct FoundGraphicCache : widget::FramebufferWidget {
    struct Painter : Widget {
        std::function<void(const DrawArgs&)> paint;
        void draw(const DrawArgs& args) override {
            nvgSave(args.vg); nvgTranslate(args.vg,-box.pos.x,-box.pos.y);
            paint(args); nvgRestore(args.vg);
        }
    };
    FoundGraphicCache(Rect bounds, std::function<void(const DrawArgs&)> paint) {
        auto* painter = new Painter;
        painter->box = bounds; painter->paint = std::move(paint); addChild(painter);
    }
    void step() override {
        float scale = APP->window && APP->window->pixelRatio < 2.f ? 2.f : 1.f;
        if (oversample != scale) { oversample = scale; setDirty(); }
        FramebufferWidget::step();
    }
    // The parent composites these between live elements on Rack's undimmed layer.
    void draw(const DrawArgs&) override {}
    void drawLayer(const DrawArgs&, int) override {}
    void drawCached(const DrawArgs& args) { FramebufferWidget::draw(args); }
};
struct FoundPanel : Widget {
    static constexpr float knobRowY = 72.5f;
    TCFoundSound* module = nullptr;
    std::shared_ptr<const View> snapshot = std::make_shared<View>();
    bool resultsOpen = false, accountOpen = false;
    int filter = 0;
    uint64_t downloadId = 0;
    double animationTime = 0., downloadFadeStart = 0.;
    std::string scrollingTitle;
    bool titleAssigned = true;
    double titleScrollStart = 0.;
    float downloadFill = 0.f, downloadOpacity = 0.f;
    float trimStart = 0.f, trimEnd = 1.f, viewStart = 0.f, viewEnd = 1.f;
    std::shared_ptr<const Sample> waveformSample;
    std::array<std::array<float, 160>, 2> waveformPeaks{};
    // Bound close-zoom geometry while retaining every visible sample plus the two view edges.
    std::array<std::array<Vec, 4098>, 2> waveformPoints{};
    size_t waveformPointCount = 0;
    SliceMap shownSlices;
    SliceMapCache sliceCache;
    FoundGraphicCache *fixedGraphics, *waveformGraphics;
    int graphicsTheme = -1;
    bool graphicsStretch = false, graphicsAssigned = false;
    float graphicsGain = 0.f, graphicsStart = -1.f, graphicsEnd = -1.f;
    int draggedMarker = -1;
    float dragX = 0.f, beatBefore = 0.f;
    PerformanceSettings markersBefore;
    std::shared_ptr<const Sample> dragSample;
    Rect authorLink;
    FoundPanel() {
        fixedGraphics = new FoundGraphicCache(Rect(Vec(11.f,1.5f),Vec(204.f,325.f)),
            [this](const DrawArgs& args) { drawFixed(args); }); addChild(fixedGraphics);
        waveformGraphics = new FoundGraphicCache(Rect(Vec(11.f,107.905512f),Vec(158.f,64.f)),
            [this](const DrawArgs& args) { drawWaveform(args); }); addChild(waveformGraphics);
    }
    void onButton(const ButtonEvent& e) override {
        auto current = snapshot->displayed();
        if (!accountOpen && !resultsOpen && current && !current->sound.local &&
                authorLink.size.x > 0.f && authorLink.contains(e.pos) &&
                e.button == GLFW_MOUSE_BUTTON_LEFT && e.action == GLFW_PRESS && trustedUrl(current->sound.source,true)) {
            system::openBrowser(current->sound.source); e.consume(this); return;
        }
        if (module && snapshot->showingAssigned && waveformSample && e.button == GLFW_MOUSE_BUTTON_LEFT &&
                e.action == GLFW_PRESS && e.pos.x >= 11.f && e.pos.x <= 169.f && e.pos.y >= 108.905512f && e.pos.y <= 170.905512f) {
            float closest = 4.f;
            draggedMarker = -1;
            for (int i = 1; i < shownSlices.count; ++i) {
                float x = 14.f + 152.f * (shownSlices.positions[i] - viewStart) / (viewEnd - viewStart);
                if (std::abs(x - e.pos.x) < closest) { closest = std::abs(x - e.pos.x); draggedMarker = i; }
            }
            int method = int(module->params[TCFoundSound::featureParam(SLICE_METHOD)].getValue());
            if ((method == 3 || (method == 4 && waveformSample->analysis->bpm > 0.)) && e.pos.y > 164.f) {
                float first = module->params[TCFoundSound::featureParam(FIRST_BEAT)].getValue();
                float x = 14.f + 152.f * (first - viewStart) / (viewEnd - viewStart);
                if (std::abs(x - e.pos.x) < 5.f) draggedMarker = -2;
            }
            if (draggedMarker != -1) {
                dragX = e.pos.x; dragSample = waveformSample;
                markersBefore = module->featureSettings(); beatBefore = markersBefore.values[FIRST_BEAT];
                e.consume(this); return;
            }
        }
        Widget::onButton(e);
    }
    void onDragMove(const DragMoveEvent& e) override {
        if (!module || draggedMarker == -1 || dragSample != snapshot->displayed() || !snapshot->showingAssigned) return;
        dragX += e.mouseDelta.x / getAbsoluteZoom();
        float point = viewStart + (dragX - 14.f) / 152.f * (viewEnd - viewStart);
        if (draggedMarker == -2) {
            module->getParamQuantity(TCFoundSound::featureParam(FIRST_BEAT))->setImmediateValue(std::clamp(point,0.f,1.f));
        } else if (shownSlices.count > 0) {
            double cell = double(trimEnd - trimStart) / shownSlices.count;
            double lower = trimStart + cell * (draggedMarker - .45), upper = trimStart + cell * (draggedMarker + .45);
            double frames = dragSample->left.size();
            point = float(dragSample->nearestZeroCrossing(std::clamp(double(point),lower,upper)*frames,lower*frames,upper*frames)/frames);
            module->sliceMarkers[draggedMarker].store((point-trimStart)/(trimEnd-trimStart));
            module->markerCount.store(shownSlices.count);
        }
        e.consume(this);
    }
    void onDragEnd(const DragEndEvent& e) override {
        if (module && snapshot->showingAssigned && draggedMarker != -1) {
            if (draggedMarker == -2) {
                float after = module->params[TCFoundSound::featureParam(FIRST_BEAT)].getValue();
                module->getParamQuantity(TCFoundSound::featureParam(FIRST_BEAT))->setImmediateValue(beatBefore);
                if (after != beatBefore) changeFeature(module,FIRST_BEAT,after);
            } else {
                auto after = module->featureSettings();
                if (after.markers != markersBefore.markers || after.markerCount != markersBefore.markerCount) {
                    auto* change = new FoundMarkerChange;
                    change->name="move slice marker"; change->moduleId=module->id;
                    change->before=markersBefore; change->after=after; APP->history->push(change);
                }
            }
        }
        draggedMarker=-1; dragSample.reset(); Widget::onDragEnd(e);
    }
    void step() override {
        double now = system::getTime();
        double elapsed = animationTime > 0. ? std::clamp(now - animationTime, 0., .1) : 0.;
        animationTime = now;
        auto current = snapshot->displayed();
        if (scrollingTitle != (current ? current->sound.name : "") || titleAssigned != snapshot->showingAssigned) {
            scrollingTitle = current ? current->sound.name : "";
            titleAssigned = snapshot->showingAssigned; titleScrollStart = now;
        }
        trimStart = module && current && snapshot->showingAssigned ?
            std::clamp(module->controlledValue(C_START), 0.f, std::nextafter(1.f, 0.f)) : 0.f;
        trimEnd = module && current && snapshot->showingAssigned ?
            std::clamp(module->controlledValue(C_END), std::max(std::nextafter(trimStart, 1.f), trimStart + std::min(.0001f, 1.f / current->left.size())), 1.f) : 1.f;
        float nextStart = std::max(0.f, trimStart - (trimEnd - trimStart) * .02f);
        float nextEnd = std::min(1.f, trimEnd + (trimEnd - trimStart) * .02f);
        bool waveformChanged = waveformSample != current || viewStart != nextStart || viewEnd != nextEnd;
        if (waveformChanged) {
            waveformSample = current; viewStart = nextStart; viewEnd = nextEnd;
            waveformPointCount = 0;
            if (!current) waveformPeaks = {};
            else if (!current->left.empty() && (double(viewEnd) - viewStart) * current->left.size() <= waveformPoints[0].size() - 2) {
                double first = double(viewStart) * current->left.size(), last = double(viewEnd) * current->left.size();
                for (int channel = 0; channel < (current->isMono() ? 1 : 2); ++channel) {
                    const auto& audio = channel ? current->right : current->left;
                    size_t point = 0;
                    for (double position = first;; position = std::min(std::floor(position) + 1., last)) {
                        size_t a = std::min(size_t(position), audio.size() - 1), b = std::min(a + 1, audio.size() - 1);
                        waveformPoints[channel][point++] = Vec(float((position - first) / (last - first)),
                            float(double(audio[a]) + (double(audio[b]) - audio[a]) * (position - a)));
                        if (position == last) break;
                    }
                    waveformPointCount = point;
                }
            }
            else if (viewStart == 0.f && viewEnd == 1.f) waveformPeaks = current->peaks;
            else for (int channel = 0; channel < (current->isMono() ? 1 : 2); ++channel) for (size_t bin = 0; bin < 160; ++bin) {
                size_t begin = size_t(std::floor((viewStart + double(viewEnd - viewStart) * bin / 160.) * current->left.size()));
                size_t end = size_t(std::ceil((viewStart + double(viewEnd - viewStart) * (bin + 1) / 160.) * current->left.size()));
                waveformPeaks[channel][bin] = current->waveformPeak(channel, begin, end);
            }
        }
        if (snapshot->downloadId != downloadId) {
            downloadId = snapshot->downloadId;
            downloadFill = 0.f; downloadOpacity = 1.f; downloadFadeStart = 0.;
        }
        if (downloadId) {
            if (snapshot->downloading) {
                downloadOpacity = 1.f; downloadFadeStart = 0.;
                if (snapshot->downloadTotal) {
                    float target = std::max(downloadFill, float(std::min(.995, double(snapshot->downloadReceived) / snapshot->downloadTotal)));
                    downloadFill += (target - downloadFill) * float(1. - std::exp(-elapsed / .09));
                }
            } else if (snapshot->downloadComplete) {
                downloadFill += (1.f - downloadFill) * float(1. - std::exp(-elapsed / .06));
                if (downloadFill >= .995f) {
                    downloadFill = 1.f;
                    if (downloadFadeStart == 0.) downloadFadeStart = now;
                }
            } else if (downloadFadeStart == 0.) {
                downloadFadeStart = now;
            }
            if (downloadFadeStart > 0.) {
                float fade = float(std::clamp((now - downloadFadeStart) / .6, 0., 1.));
                downloadOpacity = 1.f - fade * fade * (3.f - 2.f * fade);
            }
        }
        bool slicesChanged = false;
        if (module && current && snapshot->showingAssigned) {
            auto settings = module->featureSettings();
            settings.values[SLICE_COUNT] = module->controlledValue(C_SLICE);
            settings.values[SLICE_GRID] = module->controlledValue(C_GRID);
            slicesChanged = sliceCache.update(*current,trimStart,trimEnd,settings);
            shownSlices = sliceCache.map;
        } else { shownSlices = {}; sliceCache.clear(); }
        int theme = module ? module->theme.load() : 0;
        bool stretch = module && module->params[TCFoundSound::PLAYBACK_MODE].getValue() > .5f && module->controlledValue(C_GRAIN) < .5f && !module->pitchLocked();
        float gain = module && snapshot->showingAssigned ? module->params[TCFoundSound::GAIN].getValue() : 0.f;
        if (theme != graphicsTheme || stretch != graphicsStretch) fixedGraphics->setDirty();
        if (waveformChanged || slicesChanged || theme != graphicsTheme || gain != graphicsGain ||
                graphicsAssigned != snapshot->showingAssigned || graphicsStart != trimStart || graphicsEnd != trimEnd) waveformGraphics->setDirty();
        graphicsTheme = theme; graphicsStretch = stretch; graphicsGain = gain;
        graphicsAssigned = snapshot->showingAssigned; graphicsStart = trimStart; graphicsEnd = trimEnd;
        fixedGraphics->box.size = waveformGraphics->box.size = box.size;
        Widget::step();
    }
    void drawFixed(const DrawArgs& args) {
        const auto& theme = module ? module->palette() : foundThemes[0];
        auto medium = APP->window->loadFont(asset::plugin(pluginInstance,"res/fonts/Sono/static/Sono_Proportional-Medium.ttf"));
        auto title = APP->window->loadFont(asset::plugin(pluginInstance,"res/fonts/Sono/static/Sono-Bold.ttf"));
        int m = medium ? medium->handle : -1;
        auto* vg = args.vg;
        if (title) {
            nvgSave(vg);
            nvgBeginPath(vg); nvgRoundedRect(vg,60.5f,2.5f,104.f,15.f,7.5f);
            nvgStrokeColor(vg,theme.color(0xffc050)); nvgStrokeWidth(vg,1.f); nvgStroke(vg);
            nvgBeginPath(vg); nvgMoveTo(vg,116.5f,3.f); nvgLineTo(vg,156.5f,3.f);
            nvgArcTo(vg,164.f,3.f,164.f,10.f,7.f);
            nvgArcTo(vg,164.f,17.f,156.5f,17.f,7.f);
            nvgLineTo(vg,108.5f,17.f); nvgClosePath(vg);
            nvgFillColor(vg,theme.color(0xffc050)); nvgFill(vg);
            nvgFontFaceId(vg,title->handle); nvgFontSize(vg,14.4f); nvgTextLetterSpacing(vg,0.f);
            nvgTextAlign(vg,NVG_ALIGN_CENTER|NVG_ALIGN_MIDDLE);
            nvgFillColor(vg,theme.color(0xffc050));
            nvgText(vg,85.5f,10.f,"FOUND",nullptr);
            nvgFillColor(vg,nvgRGB(22,25,20)); nvgText(vg,138.5f,10.f,"SOUND",nullptr);
            nvgRestore(vg);
        }
        auto label=[&](float x,float y,const char* value) {
            for(int dx=-1;dx<=1;++dx) for(int dy=-1;dy<=1;++dy)
                if(dx||dy) textAt(vg,m,x+dx*.5f,y+dy*.5f,8.f,value,nvgRGB(0,0,0),NVG_ALIGN_CENTER);
            textAt(vg,m,x,y,8.f,value,nvgRGB(255,255,255),NVG_ALIGN_CENTER);
        };
        const float linkY = mm2px(knobRowY), labelY = mm2px(knobRowY - 5.08f);
        nvgSave(vg); nvgStrokeColor(vg,theme.color(0x8e9c63)); nvgStrokeWidth(vg,.5f); nvgLineCap(vg,NVG_ROUND);
        nvgBeginPath(vg); nvgArc(vg,mm2px(17.029867f),linkY,6.25f,1.745329252f,4.537856055f,NVG_CW);
        nvgMoveTo(vg,mm2px(14.235867f),linkY); nvgLineTo(vg,mm2px(14.9132f),linkY); nvgStroke(vg);
        nvgBeginPath(vg); nvgArc(vg,mm2px(17.029867f),linkY,6.25f,-1.396263402f,1.396263402f,NVG_CW);
        nvgMoveTo(vg,mm2px(19.146533f),linkY); nvgLineTo(vg,mm2px(19.823867f),linkY); nvgStroke(vg); nvgRestore(vg);
        label(mm2px(10.3048f),labelY,"START");label(mm2px(23.754933f),labelY,"END");
        label(mm2px(50.6552f),labelY,"GAIN");
        label(mm2px(37.205067f),labelY,module && module->params[TCFoundSound::PLAYBACK_MODE].getValue() > .5f && module->controlledValue(C_GRAIN) < .5f && !module->pitchLocked() ? "STRETCH" : "PITCH");
        label(mm2px(23.754933f),mm2px(82.2f),"SLICE");
        label(mm2px(50.6552f),mm2px(82.2f),"GRID");
        label(mm2px(23.754933f),mm2px(89.7f),"POSITION");
        label(mm2px(50.6552f),mm2px(89.7f),"SIZE");
        label(mm2px(23.754933f),mm2px(97.2f),"DENSITY");
        label(mm2px(50.6552f),mm2px(97.2f),"SCATTER");
        label(mm2px(10.3048f),320,"TRIG");label(mm2px(23.754933f),320,"V/OCT");
        label(197.023622f,263.981102f,"CLOCK");label(mm2px(37.205067f),320,"LEFT");label(mm2px(50.6552f),320,"RIGHT");
        label(197.023622f,320,"RESET");
        label(197.023622f,37.905512f,"G.ENV");label(197.023622f,93.924410f,"G.ST");
        label(197.023622f,149.943307f,"G.SS");label(197.023622f,205.962205f,"G.DIR");
    }
    void drawWaveform(const DrawArgs& args) {
        const auto& theme = module ? module->palette() : foundThemes[0];
        auto current = snapshot->displayed();
        auto* vg = args.vg;
        bool mono = current && current->isMono();
        for (int channel=0;channel<(mono?1:2);++channel) {
            float y = mono ? 139.905512f : channel ? 155.405512f : 124.405512f;
            float amplitude = mono ? 30.f : 14.5f;
            float gain = module && snapshot->showingAssigned ? std::pow(10.f,module->params[TCFoundSound::GAIN].getValue()/20.f) : 1.f;
            nvgBeginPath(vg); nvgMoveTo(vg,14,y); nvgLineTo(vg,166,y); nvgStrokeColor(vg,theme.color(0x36422b)); nvgStrokeWidth(vg,.5f); nvgStroke(vg);
            if (current) {
                nvgSave(vg); nvgIntersectScissor(vg,14,y-amplitude,152,amplitude*2.f);
                nvgBeginPath(vg);
                if (waveformPointCount) {
                    for (size_t i=0;i<waveformPointCount;++i) {
                        if (!i) nvgMoveTo(vg,14.f+152.f*waveformPoints[channel][i].x,y-waveformPoints[channel][i].y*current->waveformScale*amplitude*gain);
                        else nvgLineTo(vg,14.f+152.f*waveformPoints[channel][i].x,y-waveformPoints[channel][i].y*current->waveformScale*amplitude*gain);
                    }
                    nvgStrokeWidth(vg,.7f); nvgLineJoin(vg,NVG_ROUND);
                } else {
                    for (int i=0;i<160;++i) {
                        float x=14.f+152.f*i/159.f, peak=waveformPeaks[channel][i]*current->waveformScale*amplitude*gain;
                        if(!i) nvgMoveTo(vg,x,y-peak); else nvgLineTo(vg,x,y-peak);
                    }
                    for (int i=159;i>=0;--i) nvgLineTo(vg,14.f+152.f*i/159.f,y+waveformPeaks[channel][i]*current->waveformScale*amplitude*gain);
                    nvgClosePath(vg);
                }
                nvgSave(vg); nvgAlpha(vg,.3f);
                if (waveformPointCount) { nvgStrokeColor(vg,theme.color(channel ? 0x8e9c63 : 0xc0b46f)); nvgStroke(vg); }
                else { nvgFillColor(vg,theme.color(channel ? 0x8e9c63 : 0xc0b46f)); nvgFill(vg); }
                nvgRestore(vg);
                nvgSave(vg); nvgIntersectScissor(vg,14.f+152.f*(trimStart-viewStart)/(viewEnd-viewStart),108.905512f,152.f*(trimEnd-trimStart)/(viewEnd-viewStart),62.f);
                if (waveformPointCount) { nvgStrokeColor(vg,theme.color(channel ? 0x8e9c63 : 0xc0b46f)); nvgStroke(vg); }
                else { nvgFillColor(vg,theme.color(channel ? 0x8e9c63 : 0xc0b46f)); nvgFill(vg); }
                nvgRestore(vg); nvgRestore(vg);
            }
        }
        if (module && current && snapshot->showingAssigned) {
            for (int marker = 0; marker < 2; ++marker) {
                float x = 14.f + 152.f * ((marker ? trimEnd : trimStart) - viewStart) / (viewEnd - viewStart);
                nvgBeginPath(vg); nvgMoveTo(vg,x,108.905512f); nvgLineTo(vg,x,169.905512f);
                nvgStrokeColor(vg,theme.color(0xffc050,155)); nvgStrokeWidth(vg,.6f); nvgStroke(vg);
                nvgBeginPath(vg); nvgMoveTo(vg,x,108.905512f);
                nvgLineTo(vg,x+(marker ? -3.f : 3.f),110.655512f); nvgLineTo(vg,x,112.405512f); nvgClosePath(vg);
                nvgFillColor(vg,theme.color(0xffc050,190)); nvgFill(vg);
            }
        }
        if (module && current && snapshot->showingAssigned) {
            nvgSave(vg); nvgIntersectScissor(vg,14.f,108.905512f,152.f,62.f);
            for (int i=1;i<shownSlices.count;++i) {
                float x=14.f+152.f*(shownSlices.positions[i]-viewStart)/(viewEnd-viewStart);
                nvgBeginPath(vg); nvgMoveTo(vg,x,109.405512f); nvgLineTo(vg,x,169.405512f);
                nvgStrokeColor(vg,theme.color(0xffb000,105)); nvgStrokeWidth(vg,.5f); nvgStroke(vg);
                rect(vg,x-1.f,109.405512f,2.f,2.f,.4f,theme.color(0xffb000,190));
            }
                int method=int(module->params[TCFoundSound::featureParam(SLICE_METHOD)].getValue());
            if (method==3 || (method==4 && current->analysis->bpm>0.)) {
                float first=module->params[TCFoundSound::featureParam(FIRST_BEAT)].getValue();
                float x=14.f+152.f*(first-viewStart)/(viewEnd-viewStart);
                nvgBeginPath(vg); nvgMoveTo(vg,x,165.905512f); nvgLineTo(vg,x-2.f,169.905512f); nvgLineTo(vg,x+2.f,169.905512f); nvgClosePath(vg);
                nvgFillColor(vg,nvgRGBA(142,190,120,215)); nvgFill(vg);
            }
            nvgRestore(vg);
        }
    }
    void drawLayer(const DrawArgs& args, int layer) override {
        if (layer != 1) { Widget::drawLayer(args, layer); return; }
        const auto& theme = module ? module->palette() : foundThemes[0];
        auto medium = APP->window->loadFont(asset::plugin(pluginInstance,"res/fonts/Sono/static/Sono_Proportional-Medium.ttf"));
        auto bold = APP->window->loadFont(asset::plugin(pluginInstance,"res/fonts/Sono/static/Sono_Proportional-Bold.ttf"));
        auto numeric = APP->window->loadFont(asset::system("res/fonts/ShareTechMono-Regular.ttf"));
        int m = medium ? medium->handle : -1, b = bold ? bold->handle : -1;
        int n = numeric ? numeric->handle : m;
        NVGcolor amber = theme.color(0xffc050), white = theme.color(0xebebe4), muted = theme.color(0x99a489);
        auto* vg = args.vg;
        fixedGraphics->drawCached(args);
        auto current = snapshot->displayed();
        nvgSave(vg); nvgTranslate(vg,0,-16.f);
        textAt(vg,m,!snapshot->showingAssigned && snapshot->sample && !snapshot->busy ? 24.f : 14.f,87.905512f,5.2f,!snapshot->error.empty() ? "LOAD FAILED" : snapshot->loadingLocal ? "Loading local..." :
            snapshot->assigning ? (snapshot->pendingLocal ? "Assigning sample..." : "Downloading original...") : snapshot->showingAssigned ?
            (current ? "ASSIGNED SOUND" : snapshot->file.sound.present() ? "UNAVAILABLE" : "NO ASSIGNED SOUND") :
            snapshot->downloading && !snapshot->downloadOriginal ? "Downloading preview..." : "PREVIEW",amber);
        std::string licence = current ? (current->sound.local ? "LOCAL FILE" : licenseName(current->sound.license)) : "SAMPLE LICENCE";
        textAt(vg,b,166,87.905512f,5.2f,licence,amber,NVG_ALIGN_RIGHT);
        if (current && b >= 0) {
            const char* glyphs[2] = {"res/licenses/by.svg", "res/licenses/nc.svg"};
            int glyphCount = 0;
            if (licence == "CC0") { glyphs[0] = "res/licenses/zero.svg"; glyphCount = 1; }
            else if (licence == "CC BY") glyphCount = 1;
            else if (licence == "CC BY-NC") glyphCount = 2;
            if (glyphCount) {
                float labelWidth = nvgTextBounds(vg,0,0,licence.c_str(),nullptr,nullptr);
                nvgSave(vg); nvgTranslate(vg,166,83.905512f);
                nvgTranslate(vg,-labelWidth-4.f-(glyphCount*10.f-2.f),0);
                for (int i = 0; i < glyphCount; ++i) {
                    auto glyph = foundSvg(asset::plugin(pluginInstance,glyphs[i]), module ? module->theme.load() : 0);
                    if (glyph && glyph->getSize().x > 0.f && glyph->getSize().y > 0.f) {
                        float scale = 8.f / std::max(glyph->getSize().x,glyph->getSize().y);
                        nvgSave(vg); nvgScale(vg,scale,scale); glyph->draw(vg); nvgRestore(vg);
                    }
                    nvgTranslate(vg,10,0);
                }
                nvgRestore(vg);
            }
        }
        std::string notice = !current ? "Licence follows each selected sound" :
            current->sound.local ? "No licence metadata" :
            licence=="CC0" ? "No attribution required" :
            licence=="CC BY-NC" ? "Credit required / non-commercial use" :
            licence=="CC BY" ? "Credit creator / retain source and licence" : "Check source for licence terms";
        textAt(vg,m,166,94.905512f,4.8f,notice,muted,NVG_ALIGN_RIGHT);
        nvgSave(vg); nvgIntersectScissor(vg,14,99.905512f,152,18);
        if (m >= 0) {
            nvgFontFaceId(vg,m); nvgFontSize(vg,8.5f); nvgTextLetterSpacing(vg,0.f);
            float width = snapshot->showingAssigned ? 152.f : 131.f;
            float overflow = std::max(0.f,nvgTextBounds(vg,0,0,scrollingTitle.c_str(),nullptr,nullptr)-width);
            float offset = 0.f;
            if (overflow > 0.f) {
                double phase = overflow / 12. + 1.5;
                double time = std::fmod(std::max(0.,animationTime-titleScrollStart),phase*2.);
                offset = time < phase ? std::clamp(float((time-1.5)*12.),0.f,overflow) : overflow-std::clamp(float((time-phase-1.5)*12.),0.f,overflow);
            }
            nvgSave(vg); nvgIntersectScissor(vg,14,99.905512f,width,10.f);
            textAt(vg,m,14-offset,104.905512f,8.5f,scrollingTitle,white); nvgRestore(vg);
        }
        authorLink = {};
        if (current && !current->sound.local && !current->sound.author.empty() &&
                !(!snapshot->showingAssigned && !snapshot->error.empty()) && trustedUrl(current->sound.source,true) && m >= 0) {
            nvgFontFaceId(vg,m); nvgFontSize(vg,5.8f); nvgTextLetterSpacing(vg,0.f);
            std::string author = "by " + current->sound.author;
            constexpr float iconSize = 5.f * 2.f / 3.f;
            float width = std::min(module && snapshot->showingAssigned && module->cyclePolyphonic.load() ? 118.f : 152.f,nvgTextBounds(vg,0,0,author.c_str(),nullptr,nullptr)+6.f+iconSize);
            authorLink = Rect(Vec(14.f,94.405512f),Vec(width,7.f));
            rect(vg,14.f,110.405512f,width,7.f,.7f,muted);
            nvgSave(vg); nvgIntersectScissor(vg,16.f,110.405512f,width-6.f-iconSize,7.f);
            textAt(vg,m,16.f,113.905512f,5.8f,author,nvgRGB(0,0,0)); nvgRestore(vg);
            nvgSave(vg); nvgTranslate(vg,14.f+width-2.f-iconSize,113.905512f-iconSize*.5f);
            nvgScale(vg,2.f/3.f,2.f/3.f);
            nvgBeginPath(vg); nvgMoveTo(vg,2.f,1.f); nvgLineTo(vg,0.f,1.f);
            nvgLineTo(vg,0.f,5.f); nvgLineTo(vg,4.f,5.f); nvgLineTo(vg,4.f,3.f);
            nvgMoveTo(vg,2.f,3.f); nvgLineTo(vg,5.f,0.f);
            nvgMoveTo(vg,2.5f,0.f); nvgLineTo(vg,5.f,0.f); nvgLineTo(vg,5.f,2.5f);
            nvgStrokeColor(vg,nvgRGB(0,0,0)); nvgStrokeWidth(vg,.6f); nvgStroke(vg); nvgRestore(vg);
        } else {
            textAt(vg,m,14,113.905512f,5.8f,!snapshot->showingAssigned && !snapshot->error.empty() ? snapshot->error :
                current ?
                (current->sound.local ? "Local sample" : "by " + current->sound.author) : "",muted);
        }
        if (current && snapshot->showingAssigned && !snapshot->assigning && snapshot->error.empty() && module && module->cyclePolyphonic.load()) {
            rect(vg,135.f,110.405512f,31.f,7.f,.7f,muted);
            textAt(vg,m,150.5f,113.905512f,5.2f,"POLY ON",nvgRGB(0,0,0),NVG_ALIGN_CENTER);
        }
        nvgRestore(vg);
        textAt(vg,n,14,122.905512f,5.5f,current ? duration(current->sound.duration * viewStart) : "00:00.000",muted);
        textAt(vg,n,166,122.905512f,5.5f,current ? duration(current->sound.duration * viewEnd) : "--:--.---",muted,NVG_ALIGN_RIGHT);
        nvgRestore(vg);
        waveformGraphics->drawCached(args);
        if (downloadOpacity > 0.f) {
            nvgSave(vg); nvgAlpha(vg,downloadOpacity);
            rect(vg,14,139.280512f,152,1.25f,.625f,nvgRGBA(12,16,12,210));
            nvgIntersectScissor(vg,14,139.280512f,152,1.25f);
            nvgBeginPath(vg);
            if (snapshot->downloading && !snapshot->downloadTotal) {
                nvgRoundedRect(vg,-14.f+180.f*float(std::fmod(animationTime*.7,1.)),139.280512f,28,1.25f,.625f);
            } else {
                nvgRoundedRect(vg,14,139.280512f,152.f*downloadFill,1.25f,.625f);
            }
            nvgFillPaint(vg,nvgLinearGradient(vg,14,139.280512f,166,139.280512f,theme.color(0xffb000,110),theme.color(0xffb000,170)));
            nvgFill(vg); nvgRestore(vg);
        }
        if(module && module->playing.load() && current) {
            float position = module->progress.load();
            if (position >= viewStart && position <= viewEnd) {
                float x=14.f+152.f*(position-viewStart)/(viewEnd-viewStart);
                nvgBeginPath(vg);nvgMoveTo(vg,x,108.905512f);nvgLineTo(vg,x,169.905512f);nvgStrokeColor(vg,nvgRGB(235,235,228));nvgStrokeWidth(vg,.7f);nvgStroke(vg);
            }
        }
        if ((!snapshot->connected || !snapshot->authorized) && snapshot->error.empty()) {
            textAt(vg,n,90.f,134.655512f,7.f,"connect api first",muted,NVG_ALIGN_CENTER);
            textAt(vg,n,90.f,145.155512f,7.f,"or load local sample",muted,NVG_ALIGN_CENTER);
        }
        if (!snapshot->error.empty()) {
            nvgSave(vg); nvgIntersectScissor(vg,14,120,152,40);
            rect(vg,14,122,152,36,1.4f,nvgRGBA(12,16,12,235));
            nvgFontFaceId(vg,m); nvgFontSize(vg,6.f); nvgTextLineHeight(vg,1.3f);
            nvgTextAlign(vg,NVG_ALIGN_LEFT|NVG_ALIGN_TOP); nvgFillColor(vg,amber);
            nvgTextBox(vg,18,128,144,snapshot->error.c_str(),nullptr); nvgRestore(vg);
        }
        std::string details = !current ? "NO AUDIO LOADED" : snapshot->showingAssigned ?
            string::f("%g kHz / %s - %s",current->rate/1000.,current->channels == 1 ? "MONO" : "STEREO",current->fileType.c_str()) :
            string::f("%g kHz / PREVIEW",current->rate/1000.);
        if (n >= 0) {
            nvgFontFaceId(vg,n); nvgFontSize(vg,6.f); nvgTextLetterSpacing(vg,0.f);
            float width = nvgTextBounds(vg,0,0,details.c_str(),nullptr,nullptr);
            textAt(vg,n,90,106.905512f,width > 76.f ? 6.f*76.f/width : 6.f,details,muted,NVG_ALIGN_CENTER);
        }
        Widget::drawLayer(args,layer);
    }
};

struct ResultsOverlay : widget::OpaqueWidget {
    FoundPanel* panel = nullptr;
    void drawLayer(const DrawArgs& args,int layer) override {
        if(layer!=1)return;
        const auto& theme = panel->module ? panel->module->palette() : foundThemes[0];
        auto font=APP->window->loadFont(asset::plugin(pluginInstance,"res/fonts/Sono/static/Sono_Proportional-Medium.ttf"));int f=font?font->handle:-1;
        nvgBeginPath(args.vg);nvgRoundedRect(args.vg,0,0,box.size.x,box.size.y,2);
        nvgFillPaint(args.vg,nvgLinearGradient(args.vg,0,0,0,box.size.y,nvgRGB(35,41,30),nvgRGB(17,23,14)));nvgFill(args.vg);
        nvgStrokeColor(args.vg,theme.color(0x73603e));nvgStrokeWidth(args.vg,.5f);nvgStroke(args.vg);
        textAt(args.vg,f,5,8.266667f,6,std::to_string(panel->snapshot->totalResults)+" total results",theme.color(0xffc050));
        auto& list=panel->snapshot->results;
        for(size_t i=0;i<list.size()&&i<5;++i){
            float y=23.f+i*21.f;
            bool available = panel->module && panel->module->service.canDownload(list[i]);
            rect(args.vg,3,y,box.size.x-6,19,1,available ? nvgRGB(34,41,27) : nvgRGB(29,29,29));
            nvgSave(args.vg);nvgIntersectScissor(args.vg,7,y,box.size.x-14,19);
            textAt(args.vg,f,7,y+6,6.5f,list[i].name,available ? theme.color(0xebebdc) : nvgRGB(105,105,105));
            textAt(args.vg,f,7,y+14,5.3f,duration(list[i].duration)+" / "+licenseName(list[i].license),available ? theme.color(0xa1ae8b) : nvgRGB(83,83,83));nvgRestore(args.vg);
        }
        if(list.empty()) textAt(args.vg,f,7,40,6,panel->snapshot->busy?"Searching...":"No results yet",theme.color(0xa8af95));
        textAt(args.vg,f,7,137,5.5f,"PREV",panel->snapshot->page > 1 ? theme.color(0xffc050) : nvgRGB(83,83,83));
        textAt(args.vg,f,box.size.x-7,137,5.5f,"NEXT",panel->snapshot->next ? theme.color(0xffc050) : nvgRGB(83,83,83),NVG_ALIGN_RIGHT);
        textAt(args.vg,f,box.size.x/2,137,5.5f,"Page "+std::to_string(panel->snapshot->totalResults ? panel->snapshot->page : 0)+" / "+std::to_string(panel->snapshot->pageCount()),theme.color(0xb3bb9b),NVG_ALIGN_CENTER);
        OpaqueWidget::draw(args);
    }
    std::function<void(int)> page;
    void onButton(const ButtonEvent& e) override {
        if(e.button==GLFW_MOUSE_BUTTON_LEFT && e.action==GLFW_PRESS){
            if(e.pos.y<20){OpaqueWidget::onButton(e);return;}
            else if(e.pos.y>=130){if(e.pos.x<box.size.x/2 && panel->snapshot->page>1)page(-1);else if(e.pos.x>=box.size.x/2 && panel->snapshot->next)page(1);}
            else{int index=int((e.pos.y-23)/21);if(index>=0 && index<int(panel->snapshot->results.size()) && panel->module && panel->module->service.canDownload(panel->snapshot->results[index])){panel->module->service.select(panel->snapshot->results[index]);panel->resultsOpen=false;}}
            e.consume(this);
        }else OpaqueWidget::onButton(e);
    }
    void step() override {visible=panel->resultsOpen&&!panel->accountOpen;OpaqueWidget::step();}
};

struct AccountOverlay : widget::OpaqueWidget {
    FoundPanel* panel = nullptr;
    ui::TextField *key=nullptr,*client=nullptr,*response=nullptr;
    std::string savedClientId;
    void draw(const DrawArgs& args) override {
        const auto& theme = panel->module ? panel->module->palette() : foundThemes[0];
        nvgBeginPath(args.vg);nvgRoundedRect(args.vg,.4f,.4f,box.size.x-.8f,box.size.y-.8f,2.5f);
        nvgFillPaint(args.vg,nvgLinearGradient(args.vg,0,0,0,box.size.y,nvgRGB(35,41,30),nvgRGB(17,23,14)));nvgFill(args.vg);
        nvgStrokeColor(args.vg,theme.color(0x73603e));nvgStrokeWidth(args.vg,.8f);nvgStroke(args.vg);
        nvgBeginPath(args.vg);nvgRoundedRect(args.vg,1.3f,1.3f,box.size.x-2.6f,box.size.y-2.6f,1.8f);
        nvgStrokeColor(args.vg,theme.color(0x3a4032));nvgStrokeWidth(args.vg,.4f);nvgStroke(args.vg);
        rect(args.vg,2,2,box.size.x-4,24,1.2f,nvgRGB(38,42,33));
        nvgBeginPath(args.vg);nvgMoveTo(args.vg,7,26);nvgLineTo(args.vg,box.size.x-7,26);
        nvgMoveTo(args.vg,7,91);nvgLineTo(args.vg,box.size.x-7,91);
        nvgStrokeColor(args.vg,theme.color(0x4a4030));nvgStrokeWidth(args.vg,.5f);nvgStroke(args.vg);
        auto font=APP->window->loadFont(asset::plugin(pluginInstance,"res/fonts/Sono/static/Sono_Proportional-Medium.ttf"));int f=font?font->handle:-1;
        textAt(args.vg,f,7,8.266667f,6.3f,"FREESOUND CONNECTION",theme.color(0xffc050));
        textAt(args.vg,f,7,32,5.5f,"CLIENT ID (FOR ORIGINALS)",theme.color(0xc1ccab));
        textAt(args.vg,f,7,55,5.5f,"API KEY / CLIENT SECRET",theme.color(0xc1ccab));
        textAt(args.vg,f,7,113,5.5f,"PASTE AUTHORISATION CODE",theme.color(0xc1ccab));
        nvgSave(args.vg);nvgIntersectScissor(args.vg,7,13,box.size.x-14,12);
        nvgFontFaceId(args.vg,f); nvgFontSize(args.vg,5.f); nvgTextLineHeight(args.vg,1.f); nvgTextAlign(args.vg,NVG_ALIGN_LEFT|NVG_ALIGN_TOP);
        nvgFillColor(args.vg,theme.color(0xb7c49e));
        nvgTextBox(args.vg,7,14,box.size.x-14,panel->snapshot->accountStatus.c_str(),nullptr);nvgRestore(args.vg);
        OpaqueWidget::draw(args);
    }
    void drawLayer(const DrawArgs& args, int layer) override { if (layer == 1) draw(args); }
    void step() override {
        visible=panel->accountOpen;
        if (savedClientId != panel->snapshot->clientId) {
            savedClientId = panel->snapshot->clientId;
            client->setText(savedClientId);
        }
        OpaqueWidget::step();
    }
};

struct FoundClockPort : DarkPJ301MPort {
    FoundClockPort() {
        float scale = (box.size.x - mm2px(1.f)) / box.size.x;
        removeChild(fb);
        auto* transform = new TransformWidget;
        transform->addChild(fb); transform->scale(Vec(scale, scale));
        box.size = box.size.mult(scale); transform->box.size = box.size;
        addChild(transform);
    }
};

struct TCFoundSoundWidget : ModuleWidget {
    FoundPanel* panel;
    FoundSearch* search;
    AccountOverlay* account;
    TCFoundSound* found;
    int panelTheme = 0;
    std::string sampleDialogDirectory;
    void step() override {
        if (found) {
            if (panelTheme != found->theme.load()) {
                panelTheme = found->theme.load();
                static_cast<SvgPanel*>(getPanel())->setBackground(foundSvg(asset::plugin(pluginInstance,"res/TC-Found-Sound.svg"), panelTheme));
            }
            SampleEdit edit;
            while (found->service.takeEdit(edit)) {
                auto* change = new FoundSampleChange;
                change->name = edit.after.sound.present() ? "assign sample" : "clear sample";
                change->moduleId = found->id; change->edit = std::move(edit);
                change->resetSampleParameters(found); APP->history->push(change);
            }
            found->startRestore();
            panel->snapshot = found->service.view();
            found->showingAssigned.store(panel->snapshot->showingAssigned);
            found->syncPerformance(panel->snapshot); found->syncStorage(panel->snapshot);
            collectSnapshotAudio();
        }
        ModuleWidget::step();
    }
    void assignAction() {
        if (!found) return;
        found->syncPerformance(); found->service.assignSelected();
    }
    void toggle(int param) {
        if (!found) return;
        auto* change = new history::ParamChange();
        change->name = "change playback mode"; change->moduleId = found->id; change->paramId = param;
        change->oldValue = found->params[param].getValue(); change->newValue = 1.f - change->oldValue;
        found->paramQuantities[param]->setValue(change->newValue); APP->history->push(change);
    }
    FoundButton* button(Widget* parent, Vec pos, Vec size,const std::string& label,std::function<void()> click,bool amber=false){
        auto* b=new FoundButton();b->box.pos=mm2px(pos);b->box.size=mm2px(size);b->label=label;b->click=std::move(click);b->amber=amber;parent->addChild(b);return b;
    }
    void doSearch(int page=1,bool refresh=true){if(found){if(refresh||!found->service.canReuseSearch(search->text,panel->filter))found->service.search(search->text,panel->filter,page);panel->resultsOpen=true;}}
    TCFoundSoundWidget(TCFoundSound* module):found(module){
        setModule(module);setPanel(createPanel(asset::plugin(pluginInstance,"res/TC-Found-Sound.svg")));
        panel=new FoundPanel();panel->module=module;panel->box.size=box.size;addChild(panel);
        auto* voiceStatus = new FoundVoiceStatus;
        voiceStatus->module = module;
        voiceStatus->box = Rect(Vec(135.f, 94.405512f), Vec(31.f, 7.f));
        addChild(voiceStatus);
        addChild(createWidget<ScrewBlack>(mm2px(Vec(5.08,0))));addChild(createWidget<ScrewBlack>(mm2px(Vec(66.04,0))));
        addChild(createWidget<ScrewBlack>(mm2px(Vec(5.08,123.42))));addChild(createWidget<ScrewBlack>(mm2px(Vec(66.04,123.42))));
        search=createWidget<FoundSearch>(mm2px(Vec(4.741333,11.144)));search->box.size=mm2px(Vec(25.061333,3.386667));search->clearable=true;search->placeholder="find freesound";search->submit=[this]{doSearch();};addChild(search);
        auto* find=button(this,Vec(31.157333,11.144),Vec(11.853333,3.386667),"SEARCH",[this]{
            if(panel->accountOpen || (panel->resultsOpen && found && found->service.canReuseSearch(search->text,panel->filter))){panel->resultsOpen=panel->accountOpen=false;return;}
            doSearch(1,false);
        });
        find->rubber=find->darkRubber=true;
        find->release=std::move(find->click); find->click={};
        auto* local=button(this,Vec(44.365333,17.070667),Vec(11.853333,3.386667),"LOCAL",[this] {
            if(panel->resultsOpen || panel->accountOpen){panel->resultsOpen=panel->accountOpen=false;return;}
            if (!found) return;
            std::unique_ptr<osdialog_filters, decltype(&osdialog_filters_free)> filters(
                osdialog_filters_parse("Audio:wav,wave,w64,aif,aiff,aifc,flac,ogg,mp3;All files:*"), &osdialog_filters_free);
            std::unique_ptr<char, decltype(&std::free)> chosen(osdialog_file(OSDIALOG_OPEN,
                sampleDialogDirectory.empty() ? nullptr : sampleDialogDirectory.c_str(), nullptr, filters.get()), &std::free);
            if (!chosen) return;
            sampleDialogDirectory = system::getDirectory(chosen.get());
            panel->resultsOpen = false;
            found->service.selectLocal(chosen.get());
        });
        auto* connection=button(this,Vec(44.365333,11.144),Vec(11.853333,3.386667),"API",[this]{panel->accountOpen=!panel->accountOpen;},true);
        local->rubber=local->darkRubber=true;
        local->release=std::move(local->click); local->click={};
        local->contextMenu=[this](ui::Menu* menu) {
            menu->addChild(createCheckMenuItem("Save with patch", "", [this] { return found && found->embedLocalSamples.load(); }, [this] {
                if (!found) return;
                auto current = found->service.view();
                if (found->embedLocalSamples.load() && current->file.sound.local &&
                        !std::filesystem::is_regular_file(current->file.sound.localPath)) {
                    found->service.report("Original local file unavailable; keep Save with patch enabled"); return;
                }
                found->embedLocalSamples.store(!found->embedLocalSamples.load());
                found->storedFingerprint.clear(); found->storageFailed = false; found->syncStorage();
            }));
        };
        connection->rubber=true;
        connection->active=[this]{return panel->snapshot->connected&&panel->snapshot->authorized;};
        auto* all=button(this,Vec(4.741333,17.070667),Vec(11.853333,3.386667),"ALL",[this]{
            if(panel->resultsOpen && !panel->accountOpen && panel->filter==0 && found && found->service.canReuseSearch(search->text,0)){panel->resultsOpen=false;return;}
            panel->accountOpen=false;
            panel->filter=0;doSearch(1,false);
        });all->active=[this]{return panel->filter==0;};
        auto* zero=button(this,Vec(17.949333,17.070667),Vec(11.853333,3.386667),"CC0",[this]{
            if(panel->resultsOpen && !panel->accountOpen && panel->filter==1 && found && found->service.canReuseSearch(search->text,1)){panel->resultsOpen=false;return;}
            panel->accountOpen=false;
            panel->filter=1;doSearch(1,false);
        });zero->active=[this]{return panel->filter==1;};
        auto* by=button(this,Vec(31.157333,17.070667),Vec(11.853333,3.386667),"CC BY",[this]{
            if(panel->resultsOpen && !panel->accountOpen && panel->filter==2 && found && found->service.canReuseSearch(search->text,2)){panel->resultsOpen=false;return;}
            panel->accountOpen=false;
            panel->filter=2;doSearch(1,false);
        });by->active=[this]{return panel->filter==2;};
        for (auto* filter : {all,zero,by}) filter->rubber=filter->darkRubber=true;
        auto* assign=button(this,Vec(47.006933,58.557333),Vec(9.211733,3.386667),"ASSIGN",[this]{
            if (!found) return;
            auto state = found->service.view();
            if (state->assigning) found->service.cancelSelection();
            else if (!state->showingAssigned && state->preview && !state->busy) assignAction();
        },true);
        assign->rubber=true;
        assign->clickDisabled=[this]{return !found || (!panel->snapshot->assigning && (panel->snapshot->showingAssigned || !panel->snapshot->preview || panel->snapshot->busy || !found->service.canDownload(panel->snapshot->preview->sound)));};
        assign->active=[this]{return panel->snapshot->assigning;};
        assign->displayLabel=[this]{return panel->snapshot->assigning ? "CANCEL" :
            !panel->snapshot->showingAssigned && panel->snapshot->sample && panel->snapshot->preview ? "REPLACE" : "ASSIGN";};
        assign->contextMenu=[this](ui::Menu* menu) {
            menu->addChild(createMenuItem("Clear sample", "", [this] {
                if (!found) return;
                found->syncPerformance(); found->action(0); found->service.clearSample();
            }, !found || !found->service.assigned.load()));
        };
        auto* audition=createWidget<FoundAuditionButton>(mm2px(Vec(4.741333,58.557333)));
        audition->module=module;audition->box.size=mm2px(Vec(9.211733,3.386667));audition->label="AUDITION";
        audition->click=[this]{if(found){auto state=found->service.view();if(state->displayed()){found->action(state->showingAssigned?2:1);}}};
        addChild(audition);
        audition->rubber=true;audition->amber=true;
        audition->release=[this]{if(found)found->action(3);};
        audition->active=[this]{return found&&found->auditioning.load();};
        auto* loop=button(this,Vec(15.307733,58.557333),Vec(9.211733,3.386667),"LOOP",[this]{toggle(TCFoundSound::LOOP);},true);
        loop->disabled=[this]{return !found || !found->service.assigned.load();};
        loop->rubber=true;
        loop->contextMenu=[this](ui::Menu* menu) {
            if (!found) return;
            for (int mode = 0; mode < 2; ++mode) menu->addChild(createCheckMenuItem(mode ? "Crossfade" : "Edge fade", "",
                [this,mode]{return int(found->params[TCFoundSound::LOOP_FADE].getValue()) == mode;},
                [this,mode]{
                    auto* change = new history::ParamChange; change->name="change loop fading"; change->moduleId=found->id;
                    change->paramId=TCFoundSound::LOOP_FADE; change->oldValue=found->params[TCFoundSound::LOOP_FADE].getValue(); change->newValue=float(mode);
                    found->getParamQuantity(TCFoundSound::LOOP_FADE)->setImmediateValue(float(mode)); APP->history->push(change);
                }));
            auto* slider = new FoundFeatureSlider;
            slider->quantity=found->getParamQuantity(TCFoundSound::CROSSFADE_TIME);
            slider->box.size.x=mm2px(66.f); menu->addChild(slider);
            menu->addChild(new ui::MenuSeparator());
            menu->addChild(createCheckMenuItem("Pitch lock", "",
                [this] { return found->params[TCFoundSound::PITCH_LOCK].getValue() > .5f; },
                [this] {
                    if (found->service.assigned.load() && found->params[TCFoundSound::featureParam(SLICE_COUNT)].getValue() < .5f)
                        toggle(TCFoundSound::PITCH_LOCK);
                }, !found->service.assigned.load() || found->params[TCFoundSound::featureParam(SLICE_COUNT)].getValue() > .5f));
        };
        loop->active=[this]{return found&&found->controlledValue(C_LOOP)>.5f;};
        auto* granular = button(this,Vec(25.874133,58.557333),Vec(9.211733,3.386667),"GRAIN",[this] {
            if (found) { changeFeature(found,GRAIN_ENABLED,
                found->params[TCFoundSound::featureParam(GRAIN_ENABLED)].getValue()>.5f?0.f:1.f); }
        },true);
        granular->rubber=true;
        granular->contextMenu=[this](ui::Menu* menu) {
            if (!found) return;

                    for (int feature : {GRAIN_ENABLED,GRAIN_RANDOM,GRAIN_SYNC})
                        menu->addChild(createCheckMenuItem(featureSpecs[feature].name,"",
                            [this,feature] { return found->params[TCFoundSound::featureParam(feature)].getValue()>.5f; },
                            [this,feature] { changeFeature(found,feature,found->params[TCFoundSound::featureParam(feature)].getValue()>.5f?0.f:1.f); }));
                    auto* direction = createIndexSubmenuItem<FoundGrainDirectionItem>("Grain direction", {"Follow playhead", "Opposite playhead", "Random"},
                        [this] { return size_t(found->grainCvActive[3].load() ? found->grainCvValues[3].load() :
                            found->params[TCFoundSound::featureParam(GRAIN_DIRECTION)].getValue()); },
                        [this](size_t value) { if (!found->grainCvActive[3].load()) changeFeature(found,GRAIN_DIRECTION,float(value)); },
                        found->grainCvActive[3].load());
                    direction->module=found; menu->addChild(direction);
                for (int feature : {GRAIN_SHAPE,GRAIN_SPREAD,GRAIN_SCAN}) {
                    auto* slider = new FoundFeatureSlider;
                    slider->module=found; slider->feature=feature;
                    slider->quantity=found->getParamQuantity(TCFoundSound::featureParam(feature));
                    slider->box.size.x=mm2px(66.f);
                    menu->addChild(slider);
                }

        };
        granular->disabled=[this]{return !found || !found->service.assigned.load();};
        granular->active=[this] { return found && found->controlledValue(C_GRAIN)>.5f; };
        auto* direction = createWidget<FoundDirectionButton>(mm2px(Vec(36.440533,58.557333)));
        direction->module = module; direction->box.size = mm2px(Vec(9.211733,3.386667)); addChild(direction);
        auto* back = createWidget<FoundReturnButton>(Vec(14.f,68.405512f));
        back->box.size=Vec(7.f,7.f); back->tip=[]{return "Return to assigned sound";};
        back->shown=[this]{return found && !panel->snapshot->showingAssigned && panel->snapshot->sample && !panel->snapshot->busy;};
        back->click=[this]{if(found){found->action(4);found->service.showAssigned();}}; addChild(back);
        for (int direction : {-1,1}) {
            auto* navigation = createWidget<FoundReturnButton>(Vec(direction < 0 ? 149.f : 159.f,85.405512f));
            navigation->box.size=Vec(7.f,7.f); navigation->direction=direction;
            navigation->shown=[this]{return found && !panel->snapshot->showingAssigned;};
            navigation->tip=[direction]{return direction < 0 ? "Previous search result" : "Next search result";};
            navigation->disabled=[this,direction]{return !found || (direction < 0 ? !panel->snapshot->previewPrevious : !panel->snapshot->previewNext);};
            navigation->click=[this,direction]{if(found){found->action(4);found->service.navigatePreview(direction);}};
            addChild(navigation);
        }
        addParam(createParamCentered<FoundKnob>(mm2px(Vec(10.3048,FoundPanel::knobRowY)),module,TCFoundSound::START));
        addParam(createParamCentered<FoundKnob>(mm2px(Vec(23.754933,FoundPanel::knobRowY)),module,TCFoundSound::END));
        addParam(createParamCentered<FoundLinkButton>(mm2px(Vec(17.029867,FoundPanel::knobRowY)),module,TCFoundSound::LINK));
        addParam(createParamCentered<FoundKnob>(mm2px(Vec(37.205067,FoundPanel::knobRowY)),module,TCFoundSound::PITCH));
        addParam(createParamCentered<FoundKnob>(mm2px(Vec(50.6552,FoundPanel::knobRowY)),module,TCFoundSound::GAIN));
        auto addFeature = [&](Vec knobPosition, Vec valuePosition, int feature) {
            auto* knob = createParamCentered<FoundFeatureKnob>(mm2px(knobPosition), module, TCFoundSound::featureParam(feature));
            knob->feature = feature; knob->initParamQuantity(); addParam(knob);
            auto* display = createWidgetCentered<FoundValueDisplay>(mm2px(valuePosition));
            display->module = module; display->feature = feature; addChild(display);
        };
        addFeature(Vec(10.3048,84.f),Vec(23.754933,85.2f),SLICE_COUNT);
        addFeature(Vec(37.205067,84.f),Vec(50.6552,85.2f),SLICE_GRID);
        addFeature(Vec(10.3048,91.5f),Vec(23.754933,92.7f),GRAIN_POSITION);
        addFeature(Vec(37.205067,91.5f),Vec(50.6552,92.7f),GRAIN_SIZE);
        addFeature(Vec(10.3048,99.f),Vec(23.754933,100.2f),GRAIN_DENSITY);
        addFeature(Vec(37.205067,99.f),Vec(50.6552,100.2f),GRAIN_SCATTER);
        addInput(createInputCentered<FoundClockPort>(mm2px(Vec(66.725333,94.820267)),module,TCFoundSound::CLOCK));
        auto* tempo = createWidgetCentered<FoundTempoDisplay>(mm2px(Vec(66.725333,100.900267)));
        tempo->module=module; tempo->feature=TARGET_BPM; addChild(tempo);
        addInput(createInputCentered<DarkPJ301MPort>(mm2px(Vec(66.725333f,113.792f)),module,TCFoundSound::RESET));
        for (int i = 0; i < 4; ++i) {
            addInput(createInputCentered<DarkPJ301MPort>(mm2px(Vec(66.725333f,18.933333f + 18.971733f*i)),module,TCFoundSound::G_ENV+i));
            auto* value = createWidgetCentered<FoundValueDisplay>(mm2px(Vec(66.725333f,25.198667f + 18.971733f*i)));
            value->module=module; value->feature=GRAIN_SHAPE+i; addChild(value);
        }
        auto* startValue=createWidgetCentered<FoundValueDisplay>(mm2px(Vec(10.3048,78.58f)));startValue->module=module;startValue->paramId=TCFoundSound::START;addChild(startValue);
        auto* endValue=createWidgetCentered<FoundValueDisplay>(mm2px(Vec(23.754933,78.58f)));endValue->module=module;endValue->paramId=TCFoundSound::END;addChild(endValue);
        auto* pitchValue=createWidgetCentered<FoundValueDisplay>(mm2px(Vec(37.205067,78.58f)));pitchValue->module=module;pitchValue->paramId=TCFoundSound::PITCH;addChild(pitchValue);
        auto* gainValue=createWidgetCentered<FoundValueDisplay>(mm2px(Vec(50.6552,78.58f)));gainValue->module=module;gainValue->paramId=TCFoundSound::GAIN;addChild(gainValue);
        addInput(createInputCentered<DarkPJ301MPort>(mm2px(Vec(10.3048,113.792)),module,TCFoundSound::TRIGGER));
        addInput(createInputCentered<DarkPJ301MPort>(mm2px(Vec(23.754933,113.792)),module,TCFoundSound::VOCT));
        addOutput(createOutputCentered<DarkPJ301MPort>(mm2px(Vec(37.205067,113.792)),module,TCFoundSound::LEFT));
        addOutput(createOutputCentered<DarkPJ301MPort>(mm2px(Vec(50.6552,113.792)),module,TCFoundSound::RIGHT));
        auto* logo=new FoundLogo(module);logo->box.pos=mm2px(Vec(21.166667,122.597333));addChild(logo);
        auto* results=new ResultsOverlay();results->panel=panel;results->box.pos=mm2px(Vec(4.741333,27.738667));results->box.size=mm2px(Vec(51.477333,49.445333));results->page=[this](int delta){doSearch(panel->snapshot->page+delta);};addChild(results);
        button(results,Vec(42,1.106667),Vec(8,3.386667),"CLOSE",[this]{panel->resultsOpen=false;});
        account=new AccountOverlay();account->panel=panel;account->box.pos=mm2px(Vec(4.741333,15.546667));account->box.size=mm2px(Vec(51.477333,56.218667));addChild(account);
        account->client=createWidget<FoundSearch>(mm2px(Vec(2.4,12.869333)));account->client->box.size=mm2px(Vec(47.4,3.386667));account->addChild(account->client);
        account->key=createWidget<FoundSearch>(mm2px(Vec(2.4,20.658667)));account->key->password=true;account->key->box.size=mm2px(Vec(47.4,3.386667));account->addChild(account->key);
        account->response=createWidget<FoundSearch>(mm2px(Vec(2.4,40.301333)));account->response->password=true;account->response->box.size=mm2px(Vec(47.4,3.386667));account->addChild(account->response);
        button(account,Vec(30.146666,1.106667),Vec(10.498667,3.386667),"GET API",[]{system::openBrowser("https://freesound.org/apiv2/apply/");});
        button(account,Vec(42,1.106667),Vec(8,3.386667),"CLOSE",[this]{panel->accountOpen=false;account->key->setText("");account->response->setText("");});
        button(account,Vec(2.4,25.738667),Vec(47.4,3.386667),"SET KEY",[this]{if(found){found->service.setCredentials(account->key->text,account->client->text);account->key->setText("");}})->disabled=[this]{return panel->snapshot->connected&&panel->snapshot->authorized;};
        auto* authorize = button(account,Vec(2.4,32.512),Vec(47.4,3.386667),"AUTHORISE ORIGINAL DOWNLOADS",[this]{if(found)found->service.beginAuthorization();});
        authorize->disabled=[this]{return panel->snapshot->connected&&panel->snapshot->authorized;};
        authorize->illumination=[this]{return panel->snapshot->connected && !panel->snapshot->authorized ?
            float(.5-.5*std::cos(system::getTime()*6.283185307179586/1.6)) : 0.f;};
        button(account,Vec(2.4,45.381333),Vec(47.4,3.386667),"FINISH AUTHORISATION",[this]{if(found){found->service.authorize(account->response->text);account->response->setText("");}})->disabled=[this]{return panel->snapshot->connected&&panel->snapshot->authorized;};
        button(account,Vec(2.4,50.461333),Vec(47.4,3.386667),"REMOVE KEY",[this]{if(found){found->service.forgetCredentials();account->client->setText("");account->key->setText("");account->response->setText("");}});
    }
    void appendContextMenu(ui::Menu* menu) override {
        if(!found)return;
        menu->addChild(new ui::MenuSeparator());
        menu->addChild(createSubmenuItem("Max file duration", "", [this](ui::Menu* child) {
            for (int minutes : {1,5,10})
                child->addChild(createCheckMenuItem(minutes == 1 ? "1 minute" : std::to_string(minutes) + " minutes", "",
                    [this,minutes] { return found->service.maxFileMinutes.load() == minutes; },
                    [this,minutes] {
                        if (found->service.maxFileMinutes.exchange(minutes) != minutes && found->service.filterOverDuration.load() && panel->resultsOpen) doSearch();
                    }));
            child->addChild(new ui::MenuSeparator());
            child->addChild(createCheckMenuItem("Exclude", "", [this] { return found->service.filterOverDuration.load(); },
                [this] { if (!found->service.filterOverDuration.exchange(true) && panel->resultsOpen) doSearch(); }));
            child->addChild(createCheckMenuItem("Disable", "", [this] { return !found->service.filterOverDuration.load(); },
                [this] { if (found->service.filterOverDuration.exchange(false) && panel->resultsOpen) doSearch(); }));
        }));
        std::vector<std::string> themeNames;
        for (const auto& theme : foundThemes) themeNames.emplace_back(theme.name);
        menu->addChild(createIndexSubmenuItem("Theme", std::move(themeNames),
            [this] { return size_t(found->theme.load()); },
            [this](size_t value) {
                if (value >= foundThemes.size() || int(value) == found->theme.load()) return;
                auto* change = new FoundThemeChange;
                change->name = "change theme"; change->moduleId = found->id;
                change->before = found->theme.load(); change->after = int(value);
                found->theme.store(change->after); APP->history->push(change);
            }));
        menu->addChild(new ui::MenuSeparator());
        menu->addChild(createSubmenuItem("Tempo and beat grid", "", [this](ui::Menu* child) {
            child->addChild(createIndexSubmenuItem("Clock pulses per quarter", {"1", "2", "4", "24"},
                [this] { return size_t(found->params[TCFoundSound::CLOCK_PPQN].getValue()); },
                [this](size_t value) {
                    auto* change=new history::ParamChange; change->name="change clock resolution";
                    change->moduleId=found->id; change->paramId=TCFoundSound::CLOCK_PPQN;
                    change->oldValue=found->params[TCFoundSound::CLOCK_PPQN].getValue(); change->newValue=float(value);
                    found->getParamQuantity(TCFoundSound::CLOCK_PPQN)->setImmediateValue(float(value)); APP->history->push(change);
                }));
            if (auto sample=found->service.view()->sample)
                child->addChild(createMenuLabel(sample->analysis->bpm > 0. ?
                    string::f("Detected source: %.1f BPM", sample->analysis->bpm) : "No reliable source tempo: use manual BPM"));
            child->addChild(createMenuItem("Restore detected source tempo", "", [this] {
                found->syncPerformance(); found->service.useDetectedTempo();
            }));
            child->addChild(createSubmenuItem("Playback BPM", "", [this](ui::Menu* edit) { featureField(edit,found,TARGET_BPM); }));
            child->addChild(createSubmenuItem("Source BPM", "", [this](ui::Menu* edit) { featureField(edit,found,SOURCE_BPM); }));
            child->addChild(createMenuItem("Half source BPM", "", [this] { changeFeature(found,SOURCE_BPM,found->params[TCFoundSound::featureParam(SOURCE_BPM)].getValue()*.5f); }));
            child->addChild(createMenuItem("Double source BPM", "", [this] { changeFeature(found,SOURCE_BPM,found->params[TCFoundSound::featureParam(SOURCE_BPM)].getValue()*2.f); }));
            child->addChild(createMenuItem("Use source BPM for playback", "", [this] { changeFeature(found,TARGET_BPM,found->params[TCFoundSound::featureParam(SOURCE_BPM)].getValue()); }));
            child->addChild(createSubmenuItem("First beat (%)", "", [this](ui::Menu* edit) { featureField(edit,found,FIRST_BEAT); }));
        }));
        menu->addChild(new ui::MenuSeparator());

    }
};
Model* modelTCFoundSound = createModel<TCFoundSound,TCFoundSoundWidget>("TC-Found-Sound");
