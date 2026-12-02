#pragma once

#include "AudioChunkCache.h"

#include <AudioAssets/SoundSourceRef.h>
#include <EngineAudio/AudioPlayback.h>

// sidecar 스트림 준비 확인 공용 도움이다(Docs/Design/AudioSystem 3.46.11·3.52.4절 — 게임 쪽
// FailIfNotReady·준비 티켓과 제어 쪽 박자 재생 확정이 함께 쓴다). 정의는 AudioReadyTickets.cpp다.
namespace rocks::engine_audio_detail {

// playable의 range 청크를 모으고 상주 청크 0을 뺀다. 남은 수가 MaxReadyTicketChunks를 넘으면
// CapacityExceeded다.
Result<uint32> CollectSidecarChunks(const SoundPlayable& playable, uint32 startFrame, uint32 frames,
                                    bool includeNext, uint32 (&out)[MaxReadyTicketChunks]) noexcept;

// sidecar 형태 스트림 재생인지다(상주 재생은 준비할 것이 없다).
bool IsSidecarPlayable(const SoundPlayable& playable) noexcept;

// startFrame부터 시작 수위(StreamStartFrames)를 덮는 청크의 상태다: 모두 캐시에 있으면 Ready(상주
// 재생도), 하나라도 읽기 실패면(또는 청크 표를 읽지 못하면) Failed, 그 밖은 Pending이다.
enum class SidecarStart : uint8 {
    Ready,
    Pending,
    Failed
};

SidecarStart SidecarStartState(const SoundPlayable& playable, uint32 startFrame,
                               const AudioChunkCache& cache) noexcept;

} // namespace rocks::engine_audio_detail
