#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AudioInspectorRegistration.h"

#include "../EditorAudioLog.h"
#include "AudioInspectorEventsView.h"
#include "AudioInspectorPanel.h"
#include "AudioInspectorPlaybacksView.h"
#include "AudioInspectorTableRow.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorFramework/Panels/PanelContext.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EditorFramework/Shell/ShellPanelIds.h>
#include <Localization/Loc.h>
#include <Platform/Clock.h>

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

} // namespace

AudioInspectorRegistration::AudioInspectorRegistration(Allocator& allocator) noexcept
    : session_(allocator) {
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
                   .makeContent = PanelContentFactory::CreateRaw(
                       this, &AudioInspectorRegistration::MakePanel)},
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
    if (session_.Tick(seconds, panel && panel->IsShown()) && panel) {
        panel->Refresh();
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
        const AudioInspectorTableRow* playing = panel->Playbacks().FindShownRow(1);
        const AudioInspectorTableRow* ended = panel->Playbacks().FindShownRow(SampleEnded + 1);
        expect(playing != nullptr && !playing->IsFaded() &&
                   playing->CellText(static_cast<usize>(AudioInspectorColumn::Name)) ==
                       SamplePlaybacks[0].name,
               "the Audio Inspector shows a playing sound");
        expect(ended != nullptr && ended->IsFaded(), "the Audio Inspector fades an ended sound");
    }

    model.Reset();
    session_.SetPaused(false);
    Tick();
    panel->Refresh();
    return passed;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
