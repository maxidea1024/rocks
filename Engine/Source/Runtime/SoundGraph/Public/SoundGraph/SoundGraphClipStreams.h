#pragma once

#include <Audio/AudioChunkSource.h>
#include <Audio/AudioDecoder.h>
#include <Audio/AudioStreamDecoder.h>
#include <Audio/AudioStreamRing.h>
#include <AudioAssets/SoundStreamData.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <SoundGraph/SoundGraphTypes.h>

// 그래프 인스턴스의 상주 압축 clip 디코더 표다(Docs/Design/AudioSystem 3.57.34절). (stream clip,
// Clip Player 노드)마다 디코더·청크 원본·링 하나다. 제어 쪽이 Prepare로 만들어 덧붙이고(디코더
// Open·링은 할당이다), AudioRT의 Clip Player가 Find로 찾아 그 자리에서 Pump한다. 항목은 인스턴스와
// 함께 놓인다(지우지 않는다).
//
// 스레드: Prepare·IsPrepared는 제어 쪽 하나, Find와 찾은 항목 사용은 AudioRT 하나(그 노드)다.
namespace rocks::soundgraph {

// Clip Player 노드 하나가 stream clip 하나를 재생하는 디코더다(만든 뒤 AudioRT만 쓴다).
struct SoundGraphClipStream {
    const SoundGraphClip* clip = nullptr;
    uint32 node = 0;
    SharedPtr<const SoundStreamData> data;
    UniquePtr<audio::ResidentAudioChunkSource> chunks;
    UniquePtr<audio::AudioStreamDecoder> decoder;
    UniquePtr<audio::AudioStreamRing> ring;
    // 다음 항목이다(덧붙일 때 정해져 바뀌지 않는다).
    SoundGraphClipStream* next = nullptr;
};

class ROCKS_SOUNDGRAPH_API SoundGraphClipStreams {
public:
    // 링 용량(frame)이다(링 하한 — Clip Player 조각 입력 상한 1024보다 넉넉하다).
    static constexpr uint32 RingFrames = audio::StreamRingMinFrames;

    explicit SoundGraphClipStreams(Allocator& allocator) noexcept;

    SoundGraphClipStreams(const SoundGraphClipStreams&) = delete;
    SoundGraphClipStreams& operator=(const SoundGraphClipStreams&) = delete;

    // clip(stream)의 디코더를 nodes마다 만든다(이미 있는 (clip, node)는 건너뛴다). stream이 없으면
    // 아무것도 하지 않는다. 오류: sidecar(HasAllPayload 거짓) Unsupported, decoders에 codec이 없음
    // NotFound, 디코더 Open의 오류, 할당 실패.
    Result<void> Prepare(const SoundGraphClip& clip, Span<const uint32> nodes,
                         const audio::AudioDecoderTable& decoders) noexcept;

    // clip의 디코더를 이미 만들었는가(제어 쪽).
    bool IsPrepared(const SoundGraphClip* clip) const noexcept;

    // (clip, node)의 디코더다(AudioRT — 없으면 null).
    SoundGraphClipStream* Find(const SoundGraphClip* clip, uint32 node) const noexcept;

private:
    Allocator& allocator_;
    // 소유 목록이다(제어 쪽만 본다).
    Array<UniquePtr<SoundGraphClipStream>> owned_;
    // AudioRT가 보는 목록 머리다(제어 쪽이 Release로 바꾼다).
    SoundGraphClipStream* head_ = nullptr;
};

} // namespace rocks::soundgraph
