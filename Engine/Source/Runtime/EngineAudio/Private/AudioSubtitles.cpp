#include "AudioEngineSettingsInternal.h"

#include <Core/Diagnostics/Log.h>
#include <EngineAudio/AudioEngineSubsystem.h>
#include <EngineAudio/SubtitleObserver.h>

// 재생과 자막 관찰자를 잇는 엔진 쪽이다(Docs/Design/AudioSystem 3.59.3절).
namespace rocks {

void AudioEngineSubsystem::SetSubtitleObserver(AudioSceneId scene,
                                               SubtitleObserver* observer) noexcept {
    if (IsLiveScene(scene) && scene.index != EngineSceneIndex) {
        scenes_[scene.index].subtitleObserver = observer;
    }
}

bool AudioEngineSubsystem::IsScenePaused(AudioSceneId scene) const noexcept {
    return IsLiveScene(scene) && scenes_[scene.index].codePaused;
}

void AudioEngineSubsystem::RefreshSubtitlesEnabled() noexcept {
    subtitlesEnabled_ = !hasSettings_ || engine_audio_detail::SubtitlesEnabledVar.Get() != 0;
}

bool AudioEngineSubsystem::DeliversSubtitles(const SoundPlayable& playable,
                                             const PlayOptions& options, uint32 scene) noexcept {
    // 항목이 없는 목록은 자막이 없는 것과 같다(들리지 않으면 전처럼 끝난다).
    if (!playable.subtitles || playable.subtitles->entries.IsEmpty() || options.suppressSubtitles ||
        !subtitlesEnabled_) {
        return false;
    }

    if (scene == EngineSceneIndex) {
        if (!engineSubtitlesWarned_) {
            engineSubtitlesWarned_ = true;
            Log::Warning(LogEngineAudio,
                         "A sound with subtitles was played without a world, so its subtitles are "
                         "not shown; play dialogue through AudioWorldSubsystem. This warning is "
                         "logged once.");
        }

        return false;
    }

    return scenes_[scene].subtitleObserver != nullptr;
}

void AudioEngineSubsystem::NotifySubtitlesStarted(PlaybackHandle handle) noexcept {
    GamePlayback* playback = FindLive(handle);
    if (playback == nullptr || !playback->subtitles || playback->subtitlesStarted ||
        !IsLiveScene(AudioSceneId{playback->scene, playback->sceneEpoch})) {
        return;
    }

    SubtitleObserver* observer = scenes_[playback->scene].subtitleObserver;
    if (observer == nullptr) {
        return;
    }

    playback->subtitlesStarted = true;
    SubtitlePlayback started;
    started.handle = handle;
    started.subtitles = playback->subtitles;
    started.startSeconds = playback->subtitleStartSeconds;
    started.priority = playback->subtitlePriority;
    observer->OnSubtitlesStarted(started);
}

void AudioEngineSubsystem::NotifySubtitlesEnded(PlaybackHandle handle) noexcept {
    GamePlayback* playback = FindLive(handle);
    if (playback == nullptr || !playback->subtitlesStarted ||
        !IsLiveScene(AudioSceneId{playback->scene, playback->sceneEpoch})) {
        return;
    }

    playback->subtitlesStarted = false;
    if (SubtitleObserver* observer = scenes_[playback->scene].subtitleObserver) {
        observer->OnSubtitlesEnded(handle);
    }
}

} // namespace rocks
