#pragma once

#include <Audio/AudioSignalPatchRing.h>
#include <Core/Memory/UniquePtr.h>

// 신호 버스 듣기 하나를 게임과 제어 쪽이 나누는 상태다(Docs/Design/AudioSystem 3.60c.6절). 링은
// 믹서 RT가 쓰고 게임이 읽는다.
namespace rocks::engine_audio_detail {

struct SignalBusListening {
    UniquePtr<audio::AudioSignalPatchRing> ring;
    uint32 sampleRate = 0;
    // 원자 값이다. closed는 게임이 손잡이를 놓았다는 뜻이고 failed는 제어 쪽이 듣지 못했다는
    // 뜻이다.
    uint32 closed = 0;
    uint32 failed = 0;
};

} // namespace rocks::engine_audio_detail
