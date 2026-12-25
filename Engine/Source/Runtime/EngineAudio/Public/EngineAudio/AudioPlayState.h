#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// AudioComponent의 재생 상태다(Docs/Design/AudioSystem 3.63.7절, UE EAudioComponentPlayState).
// 여러 조건이 겹치면 Stopped, Paused, FadingOut, FadingIn, Playing 순서로 먼저 맞는 값이다.
// - Playing: 재생 중이다(로드나 voice를 기다리는 재생, 가상 재생 포함).
// - Stopped: 재생이 없다.
// - Paused: 재생이 있고 SetPaused(true)다.
// - FadingIn: FadeIn으로 시작해 올라가는 중이다.
// - FadingOut: 다 내린 뒤 끝난다(FadeOut, 0으로 내리는 AdjustVolume).
ROCKS_ENUM(ScriptType)
enum class AudioPlayState : uint8 {
    Playing = 0,
    Stopped = 1,
    Paused = 2,
    FadingIn = 3,
    FadingOut = 4,
};

} // namespace rocks
