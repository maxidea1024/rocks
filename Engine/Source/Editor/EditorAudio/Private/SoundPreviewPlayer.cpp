#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SoundPreviewPlayer.h"

#include "EditorAudioLog.h"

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
#include <UiFramework/Notifications/NotificationInfo.h>

// 에디터 사운드 미리듣기 재생기다(Docs/Design/AudioSystem 3.60.5절).
namespace rocks::editor {

namespace {

// 미리듣기 Engine Registry 문맥의 마커다("SNDPREV").
constexpr ContextId PreviewEngineContext{0x534e445052455600ull, 1};

constexpr TextLiteral PreviewFailedText = Loc("SoundPreview.Failed", "{Name} could not be played");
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

} // namespace

SoundPreviewPlayer::SoundPreviewPlayer(Allocator& allocator) noexcept
    : allocator_(allocator), preparer_(allocator) {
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

Result<void> SoundPreviewPlayer::StartEngine(EditorAssetSession& session) noexcept {
    if (engine_) {
        return Result<void>::Success();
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
    config.sharedNames = session.Packages().Registry().Names();
    config.sharedTags = shell.tags;
    config.gcWorkers = 0;
    // 로그 프레임 번호와 크래시 기록 단계는 셸이 알린다.
    config.publishProcessState = false;
    config.editor = true;
    if (auto ready = made.Value()->Initialize(config); !ready) {
        return ready;
    }

    engine_ = Move(made.Value());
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

    if (auto started = StartEngine(*session); !started) {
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
    ended_ = false;
}

void SoundPreviewPlayer::Stop() noexcept {
    if (playing_ == AssetId{}) {
        return;
    }

    if (AudioEngineSubsystem* audio = Audio(); audio != nullptr) {
        // handle은 방금까지 유효했다. 이미 끝났으면 할 일이 없다.
        (void)audio->Stop(handle_);
    }

    playing_ = AssetId{};
    handle_ = PlaybackHandle{};
    ended_ = false;
}

bool SoundPreviewPlayer::NeedsFrames() const noexcept {
    const AudioEngineSubsystem* audio = Audio();
    return audio != nullptr && audio->Stats().livePlaybacks != 0;
}

void SoundPreviewPlayer::Tick() noexcept {
    if (!NeedsFrames()) {
        return;
    }

    // 실패는 Engine이 기록한다.
    (void)engine_->RunFrame();
    HandleEnded();
}

void SoundPreviewPlayer::HandleEnded() noexcept {
    if (!ended_) {
        return;
    }

    const AssetId asset = playing_;
    const PlaybackEndReason reason = endReason_;
    playing_ = AssetId{};
    handle_ = PlaybackHandle{};
    ended_ = false;
    if (reason == PlaybackEndReason::Ignored) {
        Log::Warning(LogEditorAudio,
                     "{Sound} could not be previewed because there is no audio output device",
                     asset);
        Notify(asset, Text(NoDeviceText));
    } else if (reason == PlaybackEndReason::Failed) {
        NotifyFailed(asset, PlaybackFailedText, "Failed");
    }
}

void SoundPreviewPlayer::CloseSession() noexcept {
    playing_ = AssetId{};
    handle_ = PlaybackHandle{};
    ended_ = false;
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

void SoundPreviewPlayer::NotifyPrepareFailed(AssetId asset,
                                             const EditorSoundFailure& failure) noexcept {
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

    Log::Warning(LogEditorAudio, "{Sound} could not be previewed because of {Asset} ({Error})",
                 asset, failure.asset, error);
    Notify(asset, Move(reason));
}

void SoundPreviewPlayer::NotifyFailed(AssetId asset, TextLiteral reason,
                                      StringView detail) noexcept {
    Log::Warning(LogEditorAudio, "{Sound} could not be previewed ({Detail})", asset, detail);
    Notify(asset, Text::Format(reason, {{"Detail", Text::FromValue(detail)}}));
}

void SoundPreviewPlayer::Notify(AssetId asset, Text&& reason) noexcept {
    ui::NotificationInfo info(allocator_);
    info.text = Text::Format(PreviewFailedText, {{"Name", NameOf(asset)}});
    info.subText = Move(reason);
    info.defaultState = ui::NotificationCompletionState::Fail;
    (void)notifications_->AddShowLogLink(info);
    (void)notifications_->Add(Move(info));
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
