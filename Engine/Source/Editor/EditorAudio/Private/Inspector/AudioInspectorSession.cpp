#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AudioInspectorSession.h"

#include "../EditorAudioLog.h"
#include "../SoundPreviewPlayer.h"
#include "../TryoutAudio.h"

#include <Core/Diagnostics/Log.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EditorFramework/Shell/ShellTryoutHost.h>
#include <Engine/Engine.h>
#include <EngineAudio/AudioComponent.generated.h>
#include <EngineAudio/AudioComponent.h>
#include <EngineAudio/AudioEngineSubsystem.h>
#include <Localization/Text.h>
#include <Object/EditorDisplayText.h>
#include <Object/TypeLease.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/World.h>

namespace rocks::editor {

namespace {

// 편집기에 보이는 이름이다. 이름이 없으면 타입 이름이다.
template <class T>
void AssignLabel(const T& object, String& out) noexcept {
    if (!object.Label().IsEmpty()) {
        (void)out.TryAssign(object.Label());
        return;
    }

    auto type = object.TryGetType();
    auto name =
        type ? TypeDisplayName(type.Value().Schema()) : Result<Text>::Failure(ErrorCode::NotFound);
    if (name) {
        (void)out.TryAssign(name.Value().SourcePattern());
    }
}

} // namespace

AudioInspectorSession::AudioInspectorSession(Allocator& allocator) noexcept
    : model_(allocator), output_(allocator) {
}

AudioInspectorSession::~AudioInspectorSession() noexcept {
    Detach();
}

void AudioInspectorSession::Attach(const Engines& engines) noexcept {
    extensions_ = &engines.extensions;
    player_ = &engines.player;
    tryout_ = &engines.tryout;
}

void AudioInspectorSession::Detach() noexcept {
    if (player_ == nullptr) {
        return;
    }

    Watch({});
    model_.Reset();
    extensions_ = nullptr;
    player_ = nullptr;
    tryout_ = nullptr;
}

AudioInspectorSession::Target
AudioInspectorSession::FindEngine(AudioInspectorSource source) const noexcept {
    switch (source) {
    case AudioInspectorSource::Tryout:
        return {source, tryout_->Audio(), tryout_->SessionSerial()};
    case AudioInspectorSource::Preview:
        return {source, player_->Audio(), player_->EngineSerial()};
    case AudioInspectorSource::Automatic:
        break;
    }

    return {};
}

AudioInspectorSession::Target AudioInspectorSession::ChooseEngine() const noexcept {
    if (source_ != AudioInspectorSource::Automatic) {
        return FindEngine(source_);
    }

    const Target tryout = FindEngine(AudioInspectorSource::Tryout);
    if (tryout.audio != nullptr) {
        return tryout;
    }

    // 끝난 Tryout의 테이블은 미리듣기가 소리를 낼 때까지 남긴다.
    if (watched_.source == AudioInspectorSource::Tryout && player_->Playing().IsNull()) {
        return watched_;
    }

    return FindEngine(AudioInspectorSource::Preview);
}

AudioEngineSubsystem* AudioInspectorSession::Audio() const noexcept {
    if (watched_.audio == nullptr || player_ == nullptr) {
        return nullptr;
    }

    const Target now = FindEngine(watched_.source);
    return now.audio == watched_.audio && now.serial == watched_.serial ? now.audio : nullptr;
}

void AudioInspectorSession::Watch(const Target& target) noexcept {
    SetInspecting(false);
    SetMetering(false);
    output_.Stop();
    if (AudioEngineSubsystem* audio = Audio(); audio != nullptr) {
        audio->RequestVisualization(false);
        audio->SetVisualizedPlayback({});
    }

    watched_ = target;
    ++watchCount_;
    selected_ = 0;
    beginFailed_ = false;
    updateFailed_ = false;
    updateNow_ = true;
    ApplyVisualization();
}

void AudioInspectorSession::SetInspecting(bool inspecting) noexcept {
    AudioEngineSubsystem* audio = Audio();
    if (inspecting == inspecting_) {
        return;
    }

    if (!inspecting) {
        // 끝난 엔진은 함께 사라졌다.
        if (audio != nullptr) {
            audio->EndInspection();
        }

        inspecting_ = false;
        return;
    }

    if (audio == nullptr) {
        return;
    }

    auto begun = audio->BeginInspection();
    if (!begun) {
        if (!beginFailed_) {
            Log::Error(LogEditorAudio, "The Audio Inspector could not watch the engine ({Error})",
                       ErrorCodeName(begun.Error()));
            beginFailed_ = true;
        }

        return;
    }

    inspecting_ = true;
    model_.ClearRows();
}

void AudioInspectorSession::SetMetering(bool metering) noexcept {
    if (metering == metering_) {
        return;
    }

    // 끝난 엔진은 함께 사라졌다.
    metering_ = metering;
    if (AudioEngineSubsystem* audio = Audio(); audio != nullptr) {
        audio->RequestBusMetering(metering);
    }
}

void AudioInspectorSession::SetPaused(bool paused) noexcept {
    if (paused && player_ != nullptr) {
        Watch({});
        model_.Reset();
    }

    paused_ = paused;
}

bool AudioInspectorSession::StartsEmpty() const noexcept {
    return startedInView_ || Audio()->Stats().livePlaybacks == 0;
}

bool AudioInspectorSession::Tick(double seconds, const AudioInspectorShown& shown) noexcept {
    if (player_ == nullptr || paused_) {
        return false;
    }

    bool changed = false;
    const Target target = ChooseEngine();
    const uint64 seen = target.source == AudioInspectorSource::Tryout ? tryoutSeen_ : previewSeen_;
    tryoutSeen_ = tryout_->SessionSerial();
    previewSeen_ = player_->EngineSerial();
    const bool same = target.source == watched_.source && target.audio == watched_.audio &&
                      target.serial == watched_.serial;
    // 같은 종류의 엔진이 끝나기만 했으면 테이블을 남긴다.
    const bool ended = target.audio == nullptr && target.source == watched_.source;
    if (!same && !ended) {
        Watch(target);
        model_.Reset();
        startedInView_ = target.audio != nullptr && target.serial != seen;
        changed = true;
    }

    const bool live = Audio() != nullptr;
    if (live != wasLive_) {
        wasLive_ = live;
        changed = true;
        if (!live) {
            inspecting_ = false;
        }
    }

    startedInView_ = startedInView_ && shown.panel;
    const bool wasInspecting = inspecting_;
    SetInspecting(shown.panel && live);
    SetMetering(shown.panel && shown.buses && live);
    AudioEngineSubsystem* audio = Audio();
    output_.Update(shown.panel && shown.output ? audio : nullptr);
    if (inspecting_ && !wasInspecting) {
        awaitingSnapshots_ = !StartsEmpty();
        startedInView_ = false;
    }

    if (inspecting_ && awaitingSnapshots_) {
        if (!audio->HasPlaybackSnapshots()) {
            return changed;
        }

        awaitingSnapshots_ = false;
    }

    if (!inspecting_ || (!updateNow_ && seconds - updated_ < UpdateSeconds)) {
        return changed;
    }

    updateNow_ = false;
    updated_ = seconds;
    auto updated = model_.Update(audio->PlaybackSnapshots(), audio->PlaybackEnds(), seconds, *this);
    if (!updated && !updateFailed_) {
        Log::Error(LogEditorAudio, "The Audio Inspector could not show every playback ({Error})",
                   ErrorCodeName(updated.Error()));
        updateFailed_ = true;
    }

    return true;
}

Result<void> AudioInspectorSession::SetMuted(AssetId sound, bool muted) noexcept {
    AudioEngineSubsystem* audio = Audio();
    return audio != nullptr ? audio->SetSoundMuted(sound, muted)
                            : Result<void>::Failure(ErrorCode::NotReady);
}

Result<void> AudioInspectorSession::SetSolo(AssetId sound, bool solo) noexcept {
    AudioEngineSubsystem* audio = Audio();
    return audio != nullptr ? audio->SetSoundSolo(sound, solo)
                            : Result<void>::Failure(ErrorCode::NotReady);
}

void AudioInspectorSession::ClearMutesAndSolos() noexcept {
    if (AudioEngineSubsystem* audio = Audio(); audio != nullptr) {
        audio->ClearMutesAndSolos();
    }
}

bool AudioInspectorSession::IsMuted(AssetId sound) const noexcept {
    const AudioEngineSubsystem* audio = Audio();
    return audio != nullptr && audio->Audition().IsMuted(sound);
}

bool AudioInspectorSession::IsSolo(AssetId sound) const noexcept {
    const AudioEngineSubsystem* audio = Audio();
    return audio != nullptr && audio->Audition().IsSolo(sound);
}

bool AudioInspectorSession::HasMutesOrSolos() const noexcept {
    const AudioEngineSubsystem* audio = Audio();
    return audio != nullptr && !audio->Audition().IsEmpty();
}

Result<void> AudioInspectorSession::Stop(uint64 key) noexcept {
    AudioEngineSubsystem* audio = Audio();
    const AudioInspectorRow* row = model_.Find(key);
    if (audio == nullptr || row == nullptr || row->ended) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const PlaybackHandle handle = row->playback.handle;
    if (watched_.source != AudioInspectorSource::Tryout) {
        return audio->Stop(handle);
    }

    ShellTryoutHost* host = extensions_->Tryout();
    if (host == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    Result<void> stopped = Result<void>::Success();
    auto ran = host->RunInSession(Delegate<void(Engine&)>::CreateLambda(
        [audio, handle, &stopped](Engine&) noexcept { stopped = audio->Stop(handle); }));
    return ran ? Move(stopped) : Move(ran);
}

void AudioInspectorSession::SetShownInWorld(bool shown) noexcept {
    shownInWorld_ = shown;
    ApplyVisualization();
}

void AudioInspectorSession::SelectPlayback(uint64 key) noexcept {
    selected_ = key;
    ApplyVisualization();
}

void AudioInspectorSession::ApplyVisualization() noexcept {
    AudioEngineSubsystem* audio = Audio();
    if (audio == nullptr) {
        return;
    }

    const AudioInspectorRow* row = selected_ != 0 ? model_.Find(selected_) : nullptr;
    audio->RequestVisualization(shownInWorld_);
    audio->SetVisualizedPlayback(row != nullptr && !row->ended ? row->playback.handle
                                                               : PlaybackHandle{});
}

void AudioInspectorSession::AssetName(AssetId asset, String& out) noexcept {
    const Text name = player_->NameOf(asset);
    (void)out.TryAssign(name.SourcePattern());
}

void AudioInspectorSession::OwnerNames(ObjectHandle component, String& actor,
                                       String& name) noexcept {
    // 미리듣기 엔진에는 컴포넌트가 없다.
    Engine* engine = tryout_->RunningEngine();
    if (engine == nullptr) {
        return;
    }

    for (usize at = 0; at < engine->WorldCount(); ++at) {
        World* world = engine->WorldAt(at);
        ObjectHandle owner;
        auto read = world->With<AudioComponent>(component, [&](AudioComponent& audio) noexcept {
            AssignLabel(audio, name);
            owner = audio.GetOwner();
        });
        if (read) {
            (void)world->With<Actor>(owner,
                                     [&](Actor& value) noexcept { AssignLabel(value, actor); });
            return;
        }
    }
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
