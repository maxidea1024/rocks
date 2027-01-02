#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AudioInspectorRegistration.h"

#include "../Analyzers/SoundAnalyzers.h"
#include "../EditorAudioLog.h"
#include "AudioInspectorEventsView.h"
#include "AudioInspectorPanel.h"
#include "AudioInspectorPlaybacksView.h"
#include "AudioInspectorTableRow.h"
#include "AudioInspectorValueTable.h"

#include <AudioAssets/AudioObjectKey.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <EditorFramework/Panels/PanelContext.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EditorFramework/Shell/ShellPanelIds.h>
#include <EngineAudio/AudioControlStats.h>
#include <EngineAudio/AudioInspection.h>
#include <Localization/Loc.h>
#include <Platform/Clock.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiFramework/Lists/ListView.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral AudioInspectorNameText = Loc("AudioInspector.Name", "Audio Inspector");
constexpr TextLiteral AudioInspectorToolTipText =
    Loc("AudioInspector.ToolTip", "Shows every sound that is playing and why it can be heard.");

constexpr double NanosecondsPerSecond = 1.0e9;
constexpr double MillisecondsPerSecond = 1000.0;
constexpr StringView AudioInspectorCapture = "AudioInspectorWindow.ppm";

// 자체 검사가 지어내는 재생이다.
struct SamplePlayback {
    StringView name;
    StringView category;
    StringView actor;
    PlaybackActivity activity = PlaybackActivity::Playing;
    float volume = 1.0f;
    float peak = 0.0f;
    // 0이면 자리가 없다(cm).
    float distance = 0.0f;
    float pitch = 1.0f;
};

constexpr SamplePlayback SamplePlaybacks[] = {
    {"Music_Exploration", "Music", "", PlaybackActivity::Playing, 0.8f, 0.42f},
    {"Ambience_Wind", "Ambience", "WindSource", PlaybackActivity::Playing, 0.35f, 0.12f, 1840.0f},
    {"Footstep_Gravel", "Effects", "PlayerCharacter", PlaybackActivity::Stopping, 0.6f, 0.31f,
     120.0f, 1.08f},
    {"Generator_Loop", "Effects", "Generator", PlaybackActivity::Virtual, 0.0f, 0.0f, 9200.0f},
    {"Explosion_Large", "Effects", "Barrel", PlaybackActivity::Voiceless, 0.02f, 0.0f, 3950.0f,
     0.92f},
    {"Dialogue_Greeting", "Dialogue", "Merchant", PlaybackActivity::Waiting}};
constexpr usize SampleCount = sizeof(SamplePlaybacks) / sizeof(SamplePlaybacks[0]);
constexpr float SampleMaxDistance = 4000.0f;
// 세 번째 재생(발소리)이 끝난 줄로 남는다.
constexpr usize SampleEnded = 2;
constexpr uint64 SampleCategoryBase = 1000;
constexpr uint32 SampleOutputRate = 48000;

AssetId SampleAsset(uint64 number) noexcept {
    return AssetId{Guid{.high = 0, .low = number}};
}

class SampleNames final : public AudioInspectorNames {
public:
    void AssetName(AssetId asset, String& out) noexcept override {
        const uint64 number = asset.value.low;
        const bool category = number >= SampleCategoryBase;
        const uint64 index = number - (category ? SampleCategoryBase : 1);
        if (index < SampleCount) {
            const SamplePlayback& sample = SamplePlaybacks[index];
            (void)out.TryAssign(category ? sample.category : sample.name);
        }
    }

    void OwnerNames(ObjectHandle component, String& actor, String& name) noexcept override {
        if (component.slot < SampleCount) {
            (void)actor.TryAssign(SamplePlaybacks[component.slot].actor);
            (void)name.TryAssign("Audio");
        }
    }
};

void FillSamples(AudioPlaybackSnapshot (&out)[SampleCount]) noexcept {
    for (usize index = 0; index < SampleCount; ++index) {
        const SamplePlayback& sample = SamplePlaybacks[index];
        AudioPlaybackSnapshot& playback = out[index];
        playback.order = index + 1;
        playback.handle = {.slot = static_cast<uint32>(index), .generation = 1};
        playback.asset = SampleAsset(index + 1);
        playback.category = SampleAsset(SampleCategoryBase + index);
        playback.activity = sample.activity;
        playback.volume = sample.volume;
        playback.peak = sample.peak;
        playback.pitch = sample.pitch;
        playback.priority = 1.0f;
        playback.positioned = sample.distance > 0.0f;
        playback.attenuated = playback.positioned;
        playback.distance = sample.distance;
        playback.maxDistance = playback.positioned ? SampleMaxDistance : 0.0f;
        playback.attenuation = playback.attenuated ? sample.volume : 1.0f;
        if (!sample.actor.IsEmpty()) {
            playback.component = {
                .registry = 1, .slot = static_cast<uint32>(index), .generation = 1};
        }
    }
}

// 두 채널에 크기가 다른 사인파를 넣는다.
Result<void> FillSampleOutput(SoundAnalyzers& analyzers) noexcept {
    constexpr uint32 Channels = 2;
    constexpr uint32 BlockFrames = 480;
    constexpr uint32 BlockCount = 100;
    constexpr double Frequency = 440.0;
    constexpr float Levels[Channels] = {0.5f, 0.25f};
    if (auto reset = analyzers.Reset(Channels, SampleOutputRate); !reset) {
        return reset;
    }

    float samples[Channels][BlockFrames];
    float* const targets[Channels] = {samples[0], samples[1]};
    for (uint32 block = 0; block < BlockCount; ++block) {
        for (uint32 frame = 0; frame < BlockFrames; ++frame) {
            const double seconds = static_cast<double>(block * BlockFrames + frame) /
                                   static_cast<double>(SampleOutputRate);
            const auto wave =
                static_cast<float>(math::Sin(math::TwoPi<double> * Frequency * seconds));
            for (uint32 channel = 0; channel < Channels; ++channel) {
                samples[channel][frame] = wave * Levels[channel];
            }
        }

        analyzers.Process(targets, BlockFrames);
    }

    return Result<void>::Success();
}

} // namespace

AudioInspectorRegistration::AudioInspectorRegistration(Allocator& allocator) noexcept
    : allocator_(allocator), preferences_(allocator), session_(allocator) {
}

AudioInspectorRegistration::~AudioInspectorRegistration() noexcept {
    Release();
}

Result<void> AudioInspectorRegistration::Register(const AudioInspectorSession::Engines& engines,
                                                  const ModuleLease& lease) noexcept {
    if (token_.IsActive()) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    preferences_.Attach(engines.extensions);
    session_.Attach(engines);
    auto panel = engines.extensions.RegisterPanel(
        {.panel = {.id = AudioInspectorPanelId,
                   .displayName = Text(AudioInspectorNameText),
                   .toolTip = Text(AudioInspectorToolTipText),
                   .owner = "EditorAudio",
                   .makeContent =
                       PanelContentFactory::CreateRaw(this, &AudioInspectorRegistration::MakePanel),
                   .menu = PanelMenuPlace::Tools},
         // 열면 Output Log와 같은 탭 묶음이다.
         .placement = {.relativeTo = ShellOutputLogPanelId},
         .lease = lease,
         .selfCheck = PanelSelfCheck::CreateRaw(this, &AudioInspectorRegistration::SelfCheck),
         .openOnRegister = false});
    if (!panel) {
        Log::Error(LogEditorAudio, "The Audio Inspector panel could not be registered ({Error})",
                   ErrorCodeName(panel.Error()));
        Release();
        return Result<void>::Failure(panel.Error());
    }

    token_ = Move(panel.Value());
    return Result<void>::Success();
}

void AudioInspectorRegistration::Release() noexcept {
    // 패널이 세션과 설정을 쓰므로 먼저 닫는다.
    token_.Reset();
    panel_ = WeakPtr<AudioInspectorPanel>();
    session_.Detach();
    preferences_.Detach();
}

void AudioInspectorRegistration::Tick() noexcept {
    const SharedPtr<AudioInspectorPanel> panel = panel_.Lock();
    session_.Model().SetRetainSeconds(preferences_.Values().keepEndedMs / MillisecondsPerSecond);
    const double seconds =
        static_cast<double>(platform::MonotonicNanoseconds()) / NanosecondsPerSecond;
    const bool changed = session_.Tick(seconds, panel ? panel->Shown() : AudioInspectorShown{});
    if (panel) {
        if (changed) {
            panel->Refresh();
        }

        if (panel->Shown().output) {
            panel->UpdateOutput();
        }
    }
}

Result<SharedPtr<ui::Element>>
AudioInspectorRegistration::MakePanel(const PanelContext& context) noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    auto panel = SharedPtr<AudioInspectorPanel>::TryMake(
        context.allocator, context.allocator,
        AudioInspectorViewArgs{.session = session_,
                               .preferences = preferences_,
                               .shaper = context.shaper,
                               .assets = context.assets,
                               .kinds = context.kinds,
                               .browsing = context.assetBrowsing});
    if (!panel) {
        return Made::Failure(panel.Error());
    }

    if (auto ready = panel.Value()->Initialize(); !ready) {
        return Made::Failure(ready.Error());
    }

    panel_ = WeakPtr<AudioInspectorPanel>(panel.Value());
    return Made::Success(panel.Value());
}

Result<void> AudioInspectorRegistration::ShowSampleValues(AudioInspectorPanel& panel) noexcept {
    SampleNames names;
    const AudioBusMeterSample mixBuses[] = {
        {.key = 0, .peak = 0.7f, .rms = 0.25f, .effects = 1},
        {.key = 1, .peak = 0.4f, .rms = 0.12f, .asset = SampleAsset(SampleCategoryBase)},
        {.key = ReverbReturnBusKey, .peak = 0.08f, .rms = 0.02f, .effects = 1},
    };
    const AudioSignalBusMeterSample signalBuses[] = {
        {.key = 2,
         .asset = SampleAsset(1),
         .channels = 2,
         .readers = 3,
         .peak = 0.2f,
         .rms = 0.05f},
    };
    panel.Buses().Show(mixBuses, signalBuses, names);
    panel.Device().Show({.name = "Speakers",
                         .backend = "WASAPI",
                         .sampleRate = 48000,
                         .channels = 2,
                         .blockFrames = 256,
                         .buffers = 3,
                         .voices = 12,
                         .voiceLimit = 64,
                         .streams = 2,
                         .averageRenderNanoseconds = 310000,
                         .longestRenderNanoseconds = 1240000,
                         .renderLoadPercent = 14});

    auto bus = SharedPtr<ControlModulatorData>::TryMake(allocator_);
    auto mix = SharedPtr<ControlMixData>::TryMake(allocator_);
    if (!bus || !mix) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    bus.Value()->key = 1;
    bus.Value()->asset = SampleAsset(SampleCategoryBase);
    bus.Value()->parameter = audio::DefaultControlParameter(audio::ControlParameterKind::Volume);
    mix.Value()->key = 2;
    mix.Value()->asset = SampleAsset(1);
    AudioModulatorSnapshot modulator;
    modulator.key = 1;
    modulator.modulator = bus.Value();
    modulator.value = 0.6f;
    AudioControlMixSnapshot active;
    active.mix = mix.Value();
    active.remainingSeconds = 4.5;
    active.stageCount = 1;
    active.stages[0].bus = bus.Value();
    active.stages[0].value = 0.8f;
    active.stages[0].target = 0.6f;
    panel.Modulation().Show(Span<const AudioModulatorSnapshot>(&modulator, 1),
                            Span<const AudioControlMixSnapshot>(&active, 1), names);
    return FillSampleOutput(*session_.Output().Analyzers());
}

bool AudioInspectorRegistration::SelfCheck(ui::Element& content,
                                           const PanelSelfCheckContext& context) noexcept {
    bool passed = true;
    const auto expect = [&passed](bool condition, StringView check) noexcept {
        if (!condition) {
            Log::Error(LogEditorAudio, "Shell self-test check failed: {Check}", check);
            passed = false;
        }

        return condition;
    };

    auto* panel = ui::ElementCast<AudioInspectorPanel>(&content);
    if (!expect(panel != nullptr, "the Audio Inspector content is an AudioInspectorPanel")) {
        return false;
    }

    // 도는 엔진이 지어낸 줄을 덮어쓰지 않게 한다.
    session_.SetPaused(true);
    AudioInspectorModel& model = session_.Model();
    panel->Refresh();
    expect(panel->Playbacks().IsHintShown(), "the empty Audio Inspector shows its hint");

    AudioPlaybackSnapshot playbacks[SampleCount];
    FillSamples(playbacks);
    AudioPlaybackEnd end;
    end.serial = 1;
    end.order = SampleEnded + 1;
    end.reason = PlaybackEndReason::Stopped;
    SampleNames names;
    const Span<const AudioPlaybackSnapshot> all(playbacks, SampleCount);
    // 처음 부를 때 이미 돌던 재생은 이벤트로 적지 않으므로 빈 것으로 시작한다.
    bool filled =
        model.Update({}, {}, 0.0, names).IsOk() && model.Update(all, {}, 1.0, names).IsOk();
    playbacks[SampleEnded] = playbacks[SampleCount - 1];
    filled = filled && model
                           .Update(Span<const AudioPlaybackSnapshot>(playbacks, SampleCount - 1),
                                   Span<const AudioPlaybackEnd>(&end, 1), 2.0, names)
                           .IsOk();
    expect(filled && model.VisibleCount() == SampleCount && !model.Events().IsEmpty(),
           "the Audio Inspector lists the sample playbacks and their events");
    panel->Refresh();
    // 엔진이 없으면 모두 흐리므로 도는 것처럼 보인다.
    panel->Playbacks().Refresh(true);
    // 붙은 행은 다음 배치에서 생긴다. 화면을 그릴 길이 없으면 행은 보지 않는다.
    bool drawn = false;
    if (context.capture.IsBound()) {
        drawn = expect(context.capture.Execute(AudioInspectorCapture),
                       "the Audio Inspector is captured");
    } else if (context.drawFrames.IsBound()) {
        drawn = expect(context.drawFrames.Execute(), "the Audio Inspector is drawn");
    }

    expect(!panel->Playbacks().IsHintShown(), "the filled Audio Inspector hides its hint");
    if (drawn) {
        // 목록은 보이는 행만 만들고, 작은 화면에서는 한두 행만 들어간다. 볼 행을 굴려 들인 뒤 본다.
        const auto reveal = [panel,
                             &context](usize index) noexcept -> const AudioInspectorTableRow* {
            const AudioInspectorPlaybacksView& view = panel->Playbacks();
            const bool shown =
                view.List()->ScrollIndexIntoView(static_cast<uint32>(index)).IsOk() &&
                (context.drawFrames.IsBound() ? context.drawFrames.Execute()
                                              : context.capture.Execute(AudioInspectorCapture));
            return shown ? view.FindShownRow(index + 1) : nullptr;
        };
        const AudioInspectorTableRow* playing = reveal(0);
        expect(playing != nullptr && !playing->IsFaded() &&
                   playing->CellText(static_cast<usize>(AudioInspectorColumn::Name)) ==
                       SamplePlaybacks[0].name,
               "the Audio Inspector shows a playing sound");
        const AudioInspectorTableRow* ended = reveal(SampleEnded);
        expect(ended != nullptr && ended->IsFaded(), "the Audio Inspector fades an ended sound");
    }

    // 나머지 탭을 차례로 앞으로 가져와 찍는다. Output은 옆에 늘 보인다.
    expect(ShowSampleValues(*panel).IsOk(), "the Audio Inspector shows the sample values");
    panel->SetLive(true);
    struct TabCheck {
        StringView tab;
        StringView capture;
    };

    constexpr TabCheck Tabs[] = {
        {AudioInspectorBusesTab, "AudioInspectorBusesWindow.ppm"},
        {AudioInspectorModulationTab, "AudioInspectorModulationWindow.ppm"},
        {AudioInspectorDeviceTab, "AudioInspectorDeviceWindow.ppm"},
    };
    for (const TabCheck& check : Tabs) {
        expect(panel->Docks()->ActivateTab(check.tab).IsOk(), "an Audio Inspector tab opens");
        panel->UpdateOutput();
        if (context.capture.IsBound()) {
            expect(context.capture.Execute(check.capture), "an Audio Inspector tab is captured");
        }
    }

    expect(!panel->Buses().Table()->IsHintShown() && !panel->Device().Table()->IsHintShown() &&
               !panel->Modulation().Modulators()->IsHintShown() &&
               !panel->Modulation().Mixes()->IsHintShown(),
           "the filled Audio Inspector tabs hide their hints");
    (void)panel->Docks()->ActivateTab(AudioInspectorPlaybacksTab);
    // 지어낸 소리로 잰 Loudness도 지운다. Clear만으로는 남는다.
    SoundAnalyzers& analyzers = *session_.Output().Analyzers();
    expect(analyzers.Reset(analyzers.Channels(), SampleOutputRate).IsOk(),
           "the Audio Inspector output is reset");
    analyzers.Clear();
    panel->ClearValues();
    model.Reset();
    session_.SetPaused(false);
    Tick();
    panel->Refresh();
    return passed;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
