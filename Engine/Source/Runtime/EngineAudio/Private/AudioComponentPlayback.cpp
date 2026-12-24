#include "PlaybackFader.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EngineAudio/AudioComponent.generated.h>
#include <EngineAudio/AudioWorldSubsystem.h>
#include <World/World.h>

// AudioComponent의 페이드, 재생 상태, 알림이다(Docs/Design/AudioSystem 3.63.7절 AU11c).
//
// 알림을 받는 함수는 컴포넌트를 파괴하거나 다시 재생할 수 있다. 그래서 Broadcast 뒤에는 자신을
// 만지지 않고, 더 할 일은 World 장부로 다시 찾아서 한다.
namespace rocks {

namespace {

// 게임 코드를 불러도 되는 World인지다. 끝나는 중이면 알리지 않는다.
bool NotifiesIn(const World& world) noexcept {
    return world.State() == WorldState::Initialized || world.State() == WorldState::Playing;
}

} // namespace

Result<void> AudioComponent::Play(uint32 startFrame) noexcept {
    Result<void> played = StartPlay(startFrame, {});
    RefreshPlayState();
    return played;
}

Result<void> AudioComponent::FadeIn(float seconds, float level, uint32 startFrame,
                                    AudioFadeCurve curve) noexcept {
    const PlayFade fade{seconds, level, curve};
    if (!engine_audio_detail::IsValidFade(fade)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Result<void> played = StartPlay(startFrame, fade);
    RefreshPlayState();
    return played;
}

Result<void> AudioComponent::FadeOut(float seconds, float level, AudioFadeCurve curve) noexcept {
    const PlayFade fade{seconds, level, curve};
    if (!engine_audio_detail::IsValidFade(fade)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 엔진도 지금 목표보다 작지 않은 크기는 무시한다. 상태가 어긋나지 않게 여기서 먼저 본다.
    if (!IsPlaying() || level >= fadeTarget_) {
        return Result<void>::Success();
    }

    return SendFade(fade, true);
}

Result<void> AudioComponent::AdjustVolume(float seconds, float level,
                                          AudioFadeCurve curve) noexcept {
    const PlayFade fade{seconds, level, curve};
    if (!engine_audio_detail::IsValidFade(fade)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return IsPlaying() ? SendFade(fade, false) : Result<void>::Success();
}

Result<void> AudioComponent::SendFade(const PlayFade& fade, bool fadeOut) noexcept {
    const bool ends = fadeOut || fade.level == 0.0f;
    if (awaitingSound_) {
        // 아직 소리가 없다. 내릴 것이 없으면 취소하고, 아니면 시작할 크기만 바꾼다.
        if (ends) {
            FinishUnstartedPlay();
            return Result<void>::Success();
        }

        if (!awaitingFade_) {
            awaitingFade_ = PlayFade{};
        }

        awaitingFade_.Value().level = fade.level;
        fadeTarget_ = fade.level;
        return Result<void>::Success();
    }

    // IsPlaying이 참이면 subsystem이 있다.
    AudioWorldSubsystem* audio = Subsystem();
    auto sent = fadeOut ? audio->FadeOutPlayback(playback_, fade)
                        : audio->AdjustPlaybackVolume(playback_, fade);
    if (!sent) {
        return sent;
    }

    fadeTarget_ = fade.level;
    fadingOut_ = fadingOut_ || ends;
    // 새 페이드가 시작 페이드를 대신한다.
    fadingIn_ = false;
    RefreshPlayState();
    return Result<void>::Success();
}

AudioPlayState AudioComponent::PlayState() const noexcept {
    if (!IsPlaying()) {
        return AudioPlayState::Stopped;
    }

    if (paused_) {
        return AudioPlayState::Paused;
    }

    if (fadingOut_) {
        return AudioPlayState::FadingOut;
    }

    return fadingIn_ ? AudioPlayState::FadingIn : AudioPlayState::Playing;
}

bool AudioComponent::IsVirtualized() const noexcept {
    return virtualized_ && HasActivePlayback();
}

void AudioComponent::ResetFadeState(const Optional<PlayFade>& fade) noexcept {
    fadeTarget_ = fade ? fade.Value().level : 1.0f;
    fadingIn_ = fade && fade.Value().seconds > 0.0f;
    fadingOut_ = false;
    virtualized_ = false;
}

void AudioComponent::RefreshPlayState() noexcept {
    const AudioPlayState state = PlayState();
    if (state == notifiedState_) {
        return;
    }

    notifiedState_ = state;
    if (!HasWorld() || !NotifiesIn(GetWorld())) {
        return;
    }

    World& world = GetWorld();
    playStateChanged.Broadcast({world.Objects(), world.Access(), Handle()}, state);
}

void AudioComponent::OnPlaybackEvent(const PlaybackEvent& event) noexcept {
    // 앞 재생이나 소리를 바꾸느라 멈춘 재생이면 남긴다.
    if (!(lastPlayback_ == event.handle)) {
        return;
    }

    switch (event.kind) {
    case PlaybackEventKind::Started:
        playbackStarted_ = true;
        return;
    case PlaybackEventKind::FadedIn:
        fadingIn_ = false;
        RefreshPlayState();
        return;
    case PlaybackEventKind::Virtualized:
    case PlaybackEventKind::Realized:
        virtualized_ = event.kind == PlaybackEventKind::Virtualized;
        // 게임이 멈춘 재생은 이미 이 컴포넌트의 재생이 아니다.
        if (playback_ == event.handle && NotifiesIn(GetWorld())) {
            World& world = GetWorld();
            virtualizationChanged.Broadcast({world.Objects(), world.Access(), Handle()},
                                            virtualized_);
        }

        return;
    case PlaybackEventKind::Ended:
        break;
    }

    // 시작하지 못한 재생은 끝났다고 알리지 않는다(UE bFailedToStart). voice 없이 끝까지 간 재생과
    // 게임이 멈춘 재생은 알린다.
    const bool finished =
        !endsQuietly_ && (playbackStarted_ || event.reason == PlaybackEndReason::Stopped ||
                          event.reason == PlaybackEndReason::NaturalEnd);
    playback_ = PlaybackHandle{};
    lastPlayback_ = PlaybackHandle{};
    FinishPlayback(finished);
}

void AudioComponent::FinishUnstartedPlay() noexcept {
    awaitingSound_ = false;
    FinishPlayback(false);
}

void AudioComponent::FinishPlayback(bool finished) noexcept {
    if (!HasWorld()) {
        return;
    }

    World& world = GetWorld();
    const ObjectHandle self = Handle();
    if (finished && NotifiesIn(world)) {
        playbackFinished.Broadcast({world.Objects(), world.Access(), self});
    }

    // 받는 함수가 컴포넌트를 파괴했으면 With가 실패한다(할 일 없음).
    (void)world.With<AudioComponent>(
        self, [](AudioComponent& component) noexcept { component.RefreshPlayState(); });
    (void)world.With<AudioComponent>(
        self, [](AudioComponent& component) noexcept { component.DestroyFinished(); });
}

void AudioComponent::DestroyFinished() noexcept {
    // 알림 안에서 새로 재생했으면 그 재생이 끝날 때 다시 본다.
    if (!autoDestroy || awaitingSound_ || lastPlayback_.IsValid()) {
        return;
    }

    if (auto destroyed = Destroy(); !destroyed) {
        Log::Warning(LogEngineAudio, "Audio component #{Slot} could not auto destroy ({Error})",
                     Handle().slot, ErrorCodeName(destroyed.Error()));
    }
}

} // namespace rocks
