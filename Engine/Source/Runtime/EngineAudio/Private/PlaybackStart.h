#pragma once

#include <AudioAssets/SoundSourceRef.h>
#include <Base/Types.h>

namespace rocks::engine_audio_detail {

// 소리를 frame 자리부터 재생할 수 있는지다(Docs/Design/AudioSystem 3.63.15절). 신호 버스와 절차
// 원본은 시작 위치가 없어 처음부터만 재생한다. SoundGraph는 그래프 입력 StartTime으로
// 받는다(3.57.8절).
inline bool AcceptsStartFrame(const SoundPlayable& playable, uint32 frame) noexcept {
    if (frame == 0) {
        return true;
    }

    if (playable.signalSource ||
        (playable.generator && playable.generator->AsSoundGraph() == nullptr)) {
        return false;
    }

    const bool pastLoop = playable.looping && playable.loopEnd != 0 && frame >= playable.loopEnd;
    return frame < playable.FrameCount() && !pastLoop;
}

} // namespace rocks::engine_audio_detail
