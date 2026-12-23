#pragma once

#include <AudioAssets/SoundSubtitles.h>
#include <Core/Optional.h>
#include <EngineAudio/AudioPlayback.h>

namespace rocks {

// 자막이 있는 재생이 시작했다는 알림이다(Docs/Design/AudioSystem 3.59.3절). 소리가 나기 시작한
// 때이거나, voice를 받지 못해 소리 없이 진행하기 시작한 때다.
struct SubtitlePlayback {
    PlaybackHandle handle;
    SoundSubtitlesRef subtitles;
    // 재생 시작 위치(초, 원본 rate)다. 자막 시간은 이만큼 이미 흐른 것으로 본다.
    double startSeconds = 0.0;
    // 있으면 모든 항목의 우선순위를 덮는다(PlayOptions::subtitlePriority).
    Optional<float> priority;
};

// scene 하나의 자막 관찰자다(AudioEngineSubsystem::SetSubtitleObserver). 엔진은 자막이 있고
// 억제하지 않은 재생만 알리고, 그 재생의 onEvent 콜백보다 먼저 부른다. SubtitleWorldSubsystem이
// 구현한다 — 게임이 자막을 다른 곳에 보이려면 그 서브시스템의 목록을 읽는다.
//
// 스레드: 게임 스레드(엔진 프레임 시작의 결과 전달)다. 알림 안에서 World를 파괴하면 안 된다.
class SubtitleObserver {
public:
    virtual void OnSubtitlesStarted(const SubtitlePlayback& playback) noexcept = 0;
    // OnSubtitlesStarted를 부른 재생이 끝났다(까닭과 무관하게 한 번). scene이 해제되면 부르지
    // 않는다.
    virtual void OnSubtitlesEnded(PlaybackHandle handle) noexcept = 0;

protected:
    ~SubtitleObserver() = default;
};

} // namespace rocks
