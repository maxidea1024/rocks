#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SoundPreviewPlayer.h"

#include "EditorAudioLog.h"
#include "Inspector/AudioInspectorText.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/LogicalPath.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EngineAudio/AudioEngineSubsystem.h>
#include <Localization/Loc.h>
#include <Localization/Text.h>
#include <Object/ObjectRegistry.h>
#include <SoundGraph/SoundGraphGeneratorFactory.h>
#include <UiFramework/Notifications/NotificationInfo.h>

// 에디터 사운드 미리듣기 재생기다(Docs/Design/AudioSystem 3.60.5절).
namespace rocks::editor {

namespace {

// 미리듣기 Engine Registry 문맥의 마커다("SNDPREV").
constexpr ContextId PreviewEngineContext{0x534e445052455600ull, 1};

constexpr TextLiteral PreviewFailedText = Loc("SoundPreview.Failed", "{Name} could not be played");
constexpr TextLiteral UpdateFailedText =
    Loc("SoundPreview.UpdateFailed", "The edits of {Name} could not be applied while it plays");
constexpr TextLiteral ReplaceRejectedText =
    Loc("SoundPreview.ReplaceRejected", "The audio engine kept the previous version of the graph");
constexpr TextLiteral LoadFailedText =
    Loc("SoundPreview.LoadFailed", "{Asset} could not be read ({Detail})");
constexpr TextLiteral MissingReferenceText =
    Loc("SoundPreview.MissingReference", "{Asset} refers to an asset that is missing");
constexpr TextLiteral GraphErrorsText =
    Loc("SoundPreview.GraphErrors", "{Asset} has errors: {Detail}");
constexpr TextLiteral NoVoiceText =
    Loc("SoundPreview.NoVoice", "{Asset} has no sound clip in its dialogue contexts");
constexpr TextLiteral NotSoundText = Loc("SoundPreview.NotSound", "{Asset} is not a sound");
constexpr TextLiteral EngineFailedText =
    Loc("SoundPreview.EngineFailed", "The preview audio engine could not start ({Detail})");
constexpr TextLiteral NoDeviceText =
    Loc("SoundPreview.NoDevice", "There is no audio output device");
constexpr TextLiteral PlaybackFailedText =
    Loc("SoundPreview.PlaybackFailed", "The sound could not start ({Detail})");

// 편집을 반영하는 교체의 교차 페이드다. 바뀐 부분의 딸깍 소리를 막는 가장 짧은 길이다.
constexpr float UpdateFadeSeconds = 0.02f;

// 재생이 끝난 뒤 버스의 값이 내려오기를 기다리는 프레임 수의 상한이다. 장치가 멈추면 값도 멈춘다.
constexpr uint32 MaxTailFrames = 3600;

// sound가 그래프면 그 프로그램이다.
SharedPtr<const soundgraph::SoundGraphProgram> ProgramOf(const SoundSourceRef& sound) noexcept {
    SoundGeneratorFactory* generator = sound.Get()->generator.Get();
    const soundgraph::SoundGraphGeneratorFactory* graph =
        generator != nullptr ? generator->AsSoundGraph() : nullptr;
    return graph != nullptr ? graph->Program() : SharedPtr<const soundgraph::SoundGraphProgram>();
}

// 소리나 컨트롤 믹스가 도는지다. 믹스가 옮기는 중에 멈추면 다음 소리에서 뒤늦게 이어진다.
bool IsAudioBusy(const AudioEngineSubsystem& audio) noexcept {
    return audio.Stats().livePlaybacks != 0 || !audio.AreControlMixesSettled();
}

// Audio Inspector가 재는 버스에 아직 들리는 소리가 있는지다. 재지 않으면 거짓이다.
bool HasAudibleBus(const AudioEngineSubsystem& audio) noexcept {
    for (const AudioBusMeterSample& bus : audio.BusMeters()) {
        if (IsAudioInspectorLevelAudible(bus.peak)) {
            return true;
        }
    }

    for (const AudioSignalBusMeterSample& bus : audio.SignalBusMeters()) {
        if (IsAudioInspectorLevelAudible(bus.peak)) {
            return true;
        }
    }

    return false;
}

} // namespace

SoundPreviewPlayer::SoundPreviewPlayer(Allocator& allocator) noexcept
    : allocator_(allocator), preparer_(allocator), pins_(allocator) {
}

SoundPreviewPlayer::~SoundPreviewPlayer() noexcept {
    Detach();
}

void SoundPreviewPlayer::Attach(const Shell& shell) noexcept {
    extensions_ = &shell.extensions;
    notifications_ = &shell.notifications;
    modules_ = &shell.modules;
}

void SoundPreviewPlayer::Detach() noexcept {
    CloseSession();
    extensions_ = nullptr;
    notifications_ = nullptr;
    modules_ = nullptr;
}

AudioEngineSubsystem* SoundPreviewPlayer::Audio() const noexcept {
    return engine_ ? engine_->GetSubsystem<AudioEngineSubsystem>() : nullptr;
}

Result<void> SoundPreviewPlayer::StartEngine() noexcept {
    if (engine_) {
        return Result<void>::Success();
    }

    EditorAssetSession* session = extensions_ != nullptr ? extensions_->AssetSession() : nullptr;
    if (session == nullptr || !session->IsOpen()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto made = UniquePtr<Engine>::TryMake(allocator_, allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    subsystems_[0] = AudioEngineSubsystemType();
    const ShellEngineContext& shell = extensions_->EngineContext();
    EngineConfig config;
    config.context = PreviewEngineContext;
    config.subsystems = Span<const EngineSubsystemType>(subsystems_, 1);
    config.modules = modules_;
    config.settings = shell.settings;
    config.sharedNames = session->Packages().Registry().Names();
    config.sharedTags = shell.tags;
    config.gcWorkers = 0;
    // 로그 프레임 번호와 크래시 기록 단계는 셸이 알린다.
    config.publishProcessState = false;
    config.editor = true;
    if (auto ready = made.Value()->Initialize(config); !ready) {
        return ready;
    }

    engine_ = Move(made.Value());
    ++engineSerial_;
    // 이 엔진에는 에셋 서브시스템이 없다. 콘솔이 받은 경로는 에디터의 색인에서 찾는다.
    if (AudioEngineSubsystem* audio = Audio(); audio != nullptr) {
        audio->SetSoundPathResolver(AudioEngineSubsystem::SoundPathResolver::CreateLambda(
            [this](StringView path) noexcept { return FindAsset(path); }));
    }

    SetForeground(foreground_);
    return Result<void>::Success();
}

void SoundPreviewPlayer::Toggle(AssetId asset) noexcept {
    if (IsPlaying(asset)) {
        Stop();
        return;
    }

    Play(asset);
}

void SoundPreviewPlayer::Play(AssetId asset) noexcept {
    Stop();
    EditorAssetSession* session = extensions_ != nullptr ? extensions_->AssetSession() : nullptr;
    if (session == nullptr || !session->IsOpen()) {
        Log::Warning(LogEditorAudio, "{Asset} cannot be previewed without an open asset session",
                     asset);
        return;
    }

    EditorSoundFailure failure(allocator_);
    auto sound = preparer_.Prepare(session->Packages(), asset, failure);
    if (!sound) {
        NotifyPrepareFailed(asset, failure);
        return;
    }

    if (auto started = StartEngine(); !started) {
        NotifyFailed(asset, EngineFailedText, ErrorCodeName(started.Error()));
        return;
    }

    const auto onEvent = [this](const PlaybackEvent& event) noexcept {
        if (event.handle == handle_ && event.kind == PlaybackEventKind::Ended) {
            endReason_ = event.reason;
            ended_ = true;
        }
    };
    auto callback = PlaybackEventCallback::TryCreate(allocator_, onEvent);
    if (!callback) {
        NotifyFailed(asset, PlaybackFailedText, ErrorCodeName(callback.Error()));
        return;
    }

    PlayOptions options;
    options.isUiSound = true;
    options.reverb = false;
    options.suppressSubtitles = true;
    options.onEvent = Move(callback.Value());
    auto played = Audio()->Play2D(sound.Value(), Move(options));
    if (!played) {
        NotifyFailed(asset, PlaybackFailedText, ErrorCodeName(played.Error()));
        return;
    }

    handle_ = played.Value();
    playing_ = asset;
    endReason_ = PlaybackEndReason::None;
    channels_ = sound.Value().Get()->ChannelCount();
    program_ = ProgramOf(sound.Value());
    pins_.Reset();
    ended_ = false;
    updateFailureShown_ = false;
    replaceFailureSeen_ = false;
}

SoundPreviewUpdate
SoundPreviewPlayer::UpdateGraph(AssetId asset, const soundgraph::SoundGraphPatchSources* patches,
                                bool canPrepare) noexcept {
    EditorAssetSession* session = extensions_ != nullptr ? extensions_->AssetSession() : nullptr;
    AudioEngineSubsystem* audio = Audio();
    if (!IsPlaying(asset) || session == nullptr || !session->IsOpen() || audio == nullptr) {
        return SoundPreviewUpdate::NotPlaying;
    }

    if (audio->IsReplacingGraph(handle_)) {
        return SoundPreviewUpdate::Waiting;
    }

    HandleReplaceFailed();
    const auto fail = [&](Text&& reason, ErrorCode error) noexcept {
        NotifyUpdateFailed(Move(reason), ErrorCodeName(error));
        return SoundPreviewUpdate::Failed;
    };

    SoundSourceRef sound;
    EditorGraphRebuild rebuilt = EditorGraphRebuild::NeedsPrepare;
    if (patches != nullptr) {
        auto made = preparer_.Rebuild(session->Packages(), asset, *patches, sound);
        if (!made) {
            return fail(Text::FromValue(ErrorCodeName(made.Error())), made.Error());
        }

        rebuilt = made.Value();
    }

    switch (rebuilt) {
    case EditorGraphRebuild::Unchanged:
        return SoundPreviewUpdate::Unchanged;
    case EditorGraphRebuild::Errors:
        return SoundPreviewUpdate::Errors;
    case EditorGraphRebuild::Rebuilt:
        break;
    case EditorGraphRebuild::NeedsPrepare: {
        if (!canPrepare) {
            return SoundPreviewUpdate::Waiting;
        }

        EditorSoundFailure failure(allocator_);
        auto prepared = preparer_.Prepare(session->Packages(), asset, failure);
        if (!prepared) {
            return failure.problem == EditorSoundProblem::GraphErrors
                       ? SoundPreviewUpdate::Errors
                       : fail(ReasonOf(failure), failure.error);
        }

        sound = Move(prepared.Value());
        break;
    }
    }

    // 채널 수가 다르면 같은 voice로 이을 수 없다.
    if (sound.Get()->ChannelCount() != channels_) {
        Play(asset);
        return IsPlaying(asset) ? SoundPreviewUpdate::Restarted : SoundPreviewUpdate::Failed;
    }

    if (auto replaced = audio->ReplaceGraph(handle_, sound, UpdateFadeSeconds,
                                            soundgraph::SoundGraphReplaceMode::KeepState);
        !replaced) {
        // 스냅숏은 새 그래프다. 다음 편집은 전체 준비부터 한다.
        preparer_.Release();
        return fail(Text::FromValue(ErrorCodeName(replaced.Error())), replaced.Error());
    }

    replaceFailureSeen_ = false;
    program_ = ProgramOf(sound);
    pins_.Reset();
    return SoundPreviewUpdate::Applied;
}

void SoundPreviewPlayer::NotifyUpdateFailed(Text&& reason, StringView error) noexcept {
    Log::Warning(LogEditorAudio,
                 "The edits of {Sound} could not be applied to its preview ({Error})", playing_,
                 error);
    if (!updateFailureShown_) {
        updateFailureShown_ = true;
        Notify(playing_, UpdateFailedText, Move(reason));
    }
}

void SoundPreviewPlayer::HandleReplaceFailed() noexcept {
    const AudioEngineSubsystem* audio = Audio();
    if (replaceFailureSeen_ || playing_ == AssetId{} || audio == nullptr ||
        !audio->HasGraphReplaceFailed(handle_)) {
        return;
    }

    // 쥔 스냅숏은 재생하지 못한 그래프다. 두면 같은 결과의 편집을 바뀐 것이 없다고 본다.
    replaceFailureSeen_ = true;
    preparer_.Release();
    NotifyUpdateFailed(Text(ReplaceRejectedText), "Rejected");
}

bool SoundPreviewPlayer::WatchPins(AssetId asset, Span<const SoundPreviewPin> pins) noexcept {
    if (!IsPlaying(asset)) {
        return true;
    }

    if (auto set = pins_.SetPins(pins); !set) {
        Log::Warning(LogEditorAudio, "The pin values of {Sound} could not be watched ({Error})",
                     asset, ErrorCodeName(set.Error()));
        return false;
    }

    UpdatePinWatch();
    return true;
}

void SoundPreviewPlayer::UpdatePinWatch() noexcept {
    AudioEngineSubsystem* audio = Audio();
    const uint64 revision = preparer_.ProbeRevision();
    if (audio == nullptr || !program_ || (!pins_.IsStale() && revision == probeRevision_)) {
        return;
    }

    // 반영에 실패해 재료를 놓았으면 재생 중인 프로그램의 출처가 없다. 걸려 있는 묶음을 그대로 둔다.
    const soundgraph::SoundGraphProbeTable* probes = preparer_.ProbesFor(program_.Get());
    if (probes == nullptr) {
        return;
    }

    probeRevision_ = revision;
    auto made = pins_.Rebuild(program_, *probes);
    const auto set = made ? audio->SetGraphProbes(handle_, Move(made.Value()))
                          : Result<void>::Failure(made.Error());
    if (set) {
        pinWatchFailed_ = false;
        return;
    }

    // 다음 프레임에 다시 건다. 계속 실패해도 로그는 한 번이다.
    pins_.MarkStale();
    if (!pinWatchFailed_) {
        pinWatchFailed_ = true;
        Log::Warning(LogEditorAudio, "The pin values of {Sound} could not be watched ({Error})",
                     playing_, ErrorCodeName(set.Error()));
    }
}

soundgraph::SoundGraphProbeReading SoundPreviewPlayer::ReadPin(AssetId asset,
                                                               usize index) noexcept {
    return IsPlaying(asset) ? pins_.Read(index) : soundgraph::SoundGraphProbeReading{};
}

bool SoundPreviewPlayer::IsPinMissing(AssetId asset, usize index) const noexcept {
    return IsPlaying(asset) && pins_.IsMissing(index);
}

AssetId
SoundPreviewPlayer::PinAsset(const soundgraph::SoundGraphProbeReading& value) const noexcept {
    if (value.hasValue && value.type == soundgraph::SoundPinType::Clip) {
        return preparer_.GraphClip(value.integer);
    }

    if (value.hasValue && value.type == soundgraph::SoundPinType::WaveTableBank) {
        return preparer_.GraphWaveTableBank(value.integer);
    }

    return AssetId{};
}

void SoundPreviewPlayer::Stop() noexcept {
    if (playing_ == AssetId{}) {
        return;
    }

    if (AudioEngineSubsystem* audio = Audio(); audio != nullptr) {
        // handle은 방금까지 유효했다. 이미 끝났으면 할 일이 없다.
        (void)audio->Stop(handle_);
    }

    ForgetPlayback();
}

void SoundPreviewPlayer::ForgetPlayback() noexcept {
    playing_ = AssetId{};
    handle_ = PlaybackHandle{};
    ended_ = false;
    program_.Reset();
    pins_.Reset();
}

bool SoundPreviewPlayer::NeedsFrames() const noexcept {
    const AudioEngineSubsystem* audio = Audio();
    // 버스를 재는 동안에는 잔향이 다 줄어 바닥까지 내려온 값을 보인다.
    return audio != nullptr &&
           (IsAudioBusy(*audio) || (tailFrames_ < MaxTailFrames && HasAudibleBus(*audio)));
}

void SoundPreviewPlayer::SetForeground(bool foreground) noexcept {
    foreground_ = foreground;
    if (AudioEngineSubsystem* audio = Audio(); audio != nullptr) {
        audio->SetApplicationForeground(foreground);
    }
}

void SoundPreviewPlayer::Tick() noexcept {
    if (!NeedsFrames()) {
        return;
    }

    tailFrames_ = IsAudioBusy(*Audio()) ? 0 : tailFrames_ + 1;
    // 실패는 Engine이 기록한다.
    (void)engine_->RunFrame();
    HandleEnded();
    HandleReplaceFailed();
}

void SoundPreviewPlayer::HandleEnded() noexcept {
    if (!ended_) {
        return;
    }

    const AssetId asset = playing_;
    const PlaybackEndReason reason = endReason_;
    ForgetPlayback();
    if (reason == PlaybackEndReason::Ignored) {
        Log::Warning(LogEditorAudio,
                     "{Sound} could not be previewed because there is no audio output device",
                     asset);
        Notify(asset, PreviewFailedText, Text(NoDeviceText));
    } else if (reason == PlaybackEndReason::Failed) {
        NotifyFailed(asset, PlaybackFailedText, "Failed");
    }
}

void SoundPreviewPlayer::CloseSession() noexcept {
    ForgetPlayback();
    if (engine_) {
        if (auto stopped = engine_->Shutdown(); !stopped) {
            Log::Error(LogEditorAudio, "The preview audio engine did not stop cleanly ({Error})",
                       ErrorCodeName(stopped.Error()));
        }

        engine_.Reset();
    }

    preparer_.Release();
}

Text SoundPreviewPlayer::NameOf(AssetId asset) const noexcept {
    EditorAssetSession* session = extensions_ != nullptr ? extensions_->AssetSession() : nullptr;
    if (session != nullptr && session->IsOpen()) {
        const AssetIndex* index = session->Packages().Index();
        auto entry = index != nullptr
                         ? index->FindById(asset)
                         : Result<const AssetIndexEntry*>::Failure(ErrorCode::NotFound);
        if (entry) {
            const StringView path = entry.Value()->path.View();
            auto parsed = ParseLogicalPath(allocator_, path);
            return Text::FromValue(parsed ? parsed.Value().Name() : path);
        }
    }

    auto text = TryFormat(allocator_, "{}", asset);
    return text ? Text::FromValue(text.Value().View()) : Text();
}

Result<AssetId> SoundPreviewPlayer::FindAsset(StringView path) const noexcept {
    EditorAssetSession* session = extensions_ != nullptr ? extensions_->AssetSession() : nullptr;
    const AssetIndex* index =
        session != nullptr && session->IsOpen() ? session->Packages().Index() : nullptr;
    if (index == nullptr) {
        return Result<AssetId>::Failure(ErrorCode::NotReady);
    }

    auto parsed = ParseLogicalPath(allocator_, path);
    if (!parsed) {
        return Result<AssetId>::Failure(parsed.Error());
    }

    auto entry = index->FindByPath(parsed.Value());
    return entry ? Result<AssetId>::Success(entry.Value()->id)
                 : Result<AssetId>::Failure(entry.Error());
}

Text SoundPreviewPlayer::ReasonOf(const EditorSoundFailure& failure) const noexcept {
    // 문구마다 쓰는 인자만 넣는다(남는 인자는 오류다).
    const StringView error = ErrorCodeName(failure.error);
    Text reason;
    switch (failure.problem) {
    case EditorSoundProblem::MissingReference:
        reason = Text::Format(MissingReferenceText, {{"Asset", NameOf(failure.asset)}});
        break;
    case EditorSoundProblem::GraphErrors:
        reason = Text::Format(
            GraphErrorsText,
            {{"Asset", NameOf(failure.asset)},
             {"Detail",
              Text::FromValue(failure.message.IsEmpty() ? error : failure.message.View())}});
        break;
    case EditorSoundProblem::NoVoice:
        reason = Text::Format(NoVoiceText, {{"Asset", NameOf(failure.asset)}});
        break;
    case EditorSoundProblem::NotSound:
        reason = Text::Format(NotSoundText, {{"Asset", NameOf(failure.asset)}});
        break;
    case EditorSoundProblem::None:
    case EditorSoundProblem::Load:
        reason = Text::Format(
            LoadFailedText, {{"Asset", NameOf(failure.asset)}, {"Detail", Text::FromValue(error)}});
        break;
    }

    return reason;
}

void SoundPreviewPlayer::NotifyPrepareFailed(AssetId asset,
                                             const EditorSoundFailure& failure) noexcept {
    Log::Warning(LogEditorAudio, "{Sound} could not be previewed because of {Asset} ({Error})",
                 asset, failure.asset, ErrorCodeName(failure.error));
    Notify(asset, PreviewFailedText, ReasonOf(failure));
}

void SoundPreviewPlayer::NotifyFailed(AssetId asset, TextLiteral reason,
                                      StringView detail) noexcept {
    Log::Warning(LogEditorAudio, "{Sound} could not be previewed ({Detail})", asset, detail);
    Notify(asset, PreviewFailedText, Text::Format(reason, {{"Detail", Text::FromValue(detail)}}));
}

void SoundPreviewPlayer::Notify(AssetId asset, TextLiteral title, Text&& reason) noexcept {
    ui::NotificationInfo info(allocator_);
    info.text = Text::Format(title, {{"Name", NameOf(asset)}});
    info.subText = Move(reason);
    info.defaultState = ui::NotificationCompletionState::Fail;
    (void)notifications_->AddShowLogLink(info);
    (void)notifications_->Add(Move(info));
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
