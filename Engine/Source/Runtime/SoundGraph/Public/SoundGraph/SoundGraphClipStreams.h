#pragma once

#include <Audio/AudioChunkRelay.h>
#include <Audio/AudioChunkSource.h>
#include <Audio/AudioDecoder.h>
#include <Audio/AudioStreamDecoder.h>
#include <Audio/AudioStreamRing.h>
#include <AudioAssets/SoundStreamData.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <SoundGraph/SoundGraphTypes.h>

namespace rocks::audio {

class AudioStreamService;

} // namespace rocks::audio

// 그래프 인스턴스의 압축 clip 디코더 테이블이다(Docs/Design/AudioSystem 3.57.34·3.60.4a절).
// (stream clip, Clip Player 노드)마다 디코더·청크 소스·링 하나다. 제어 쪽이 Prepare로 만들어
// 덧붙이고(디코더 Open·링은 할당이다), AudioRT의 Clip Player가 Find로 찾아 그 자리에서 Pump한다.
// 항목은 인스턴스와 함께 놓인다(지우지 않는다). sidecar clip의 청크는 전달기(AudioChunkRelay)가
// 디코드 서비스 스레드에서 받아 준다.
//
// 스레드: Prepare·IsPrepared는 제어 쪽 하나, Find와 찾은 항목 사용은 AudioRT 하나(그 노드)다.
namespace rocks::soundgraph {

// Clip Player의 스트림 재생 누계다(AudioRT가 원자값으로 더한다). 호스트가 쥐고 인스턴스보다 오래
// 산다.
struct SoundGraphClipStreamCounters {
    // 청크를 기다리느라 무음으로 낸 출력 frame 수다.
    uint64 starvedFrames = 0;
    // 청크·디코드 실패로 끝난 재생 수다.
    uint64 failures = 0;
};

// sidecar clip을 재생하는 데 필요한 것을 주는 쪽이다(엔진은 AudioDeviceContext). 만든 인스턴스보다
// 오래 살아야 한다. 모든 함수는 제어 쪽에서 부른다.
class SoundGraphClipStreamingHost {
public:
    // data(sidecar)의 청크 소스를 만든다. 디코드 서비스 스레드만 쓴다. 캐시가 없으면 Unsupported,
    // 할당 실패는 OutOfMemory다.
    virtual Result<UniquePtr<audio::AudioChunkSource>>
    OpenClipChunks(Allocator& allocator, const SharedPtr<const SoundStreamData>& data) noexcept = 0;

    // 전달기를 처리할 디코드 서비스다(OpenClipChunks가 성공하는 호스트는 있다).
    virtual audio::AudioStreamService* ClipStreamService() noexcept = 0;

    virtual SoundGraphClipStreamCounters& ClipStreamCounters() noexcept = 0;

protected:
    ~SoundGraphClipStreamingHost() = default;
};

// Clip Player 노드 하나가 stream clip 하나를 재생하는 디코더다(만든 뒤 AudioRT만 쓴다).
struct SoundGraphClipStream {
    const SoundGraphClip* clip = nullptr;
    uint32 node = 0;
    SharedPtr<const SoundStreamData> data;
    // 상주 clip이면 ResidentAudioChunkSource, sidecar clip이면 AudioChunkRelay다.
    UniquePtr<audio::AudioChunkSource> chunks;
    // sidecar clip의 전달기(chunks와 같은 객체)와 그것을 넣은 디코드 서비스다(상주면 null).
    audio::AudioChunkRelay* relay = nullptr;
    audio::AudioStreamService* service = nullptr;
    SoundGraphClipStreamCounters* counters = nullptr;
    UniquePtr<audio::AudioStreamDecoder> decoder;
    UniquePtr<audio::AudioStreamRing> ring;
    // 다음 항목이다(덧붙일 때 정해져 바뀌지 않는다).
    SoundGraphClipStream* next = nullptr;

    // 재생이 쓰던 청크와 전달기 칸을 모두 놓는다(AudioRT). 다시 쓰려면 디코더를 Restart한다.
    void ReleaseChunks() noexcept;
};

class ROCKS_SOUNDGRAPH_API SoundGraphClipStreams {
public:
    // 링 용량(frame)이다(링 하한 — Clip Player 조각 입력 상한 1024보다 넉넉하다).
    static constexpr uint32 RingFrames = audio::StreamRingMinFrames;

    explicit SoundGraphClipStreams(Allocator& allocator) noexcept;
    // 전달기를 서비스에서 뺀다(제어 쪽 — AudioRT가 이 인스턴스를 더 쓰지 않을 때).
    ~SoundGraphClipStreams() noexcept;

    SoundGraphClipStreams(const SoundGraphClipStreams&) = delete;
    SoundGraphClipStreams& operator=(const SoundGraphClipStreams&) = delete;

    // clip(stream)의 디코더를 nodes마다 만든다(이미 있는 (clip, node)는 건너뛴다). stream이 없으면
    // 아무것도 하지 않는다. host는 sidecar clip에 필요하고 상주 clip이면 없어도 된다(있으면 그
    // 계수를 쓴다). 오류: sidecar인데 host나 디코드 서비스가 없음 Unsupported, decoders에 codec이
    // 없음 NotFound, OpenClipChunks·디코더 Open의 오류, 할당 실패.
    Result<void> Prepare(const SoundGraphClip& clip, Span<const uint32> nodes,
                         const audio::AudioDecoderTable& decoders,
                         SoundGraphClipStreamingHost* host = nullptr) noexcept;

    // clip의 디코더를 이미 만들었는가(제어 쪽).
    bool IsPrepared(const SoundGraphClip* clip) const noexcept;

    // (clip, node)의 디코더다(AudioRT — 없으면 null).
    SoundGraphClipStream* Find(const SoundGraphClip* clip, uint32 node) const noexcept;

    // 이 테이블의 디코더인가(AudioRT).
    bool Contains(const SoundGraphClipStream* stream) const noexcept;

    // 모든 디코더의 청크를 놓는다(AudioRT — 노드 상태를 지우기 전에).
    void ReleaseChunks() noexcept;

private:
    // clip의 청크 소스를 entry에 만든다(sidecar면 전달기 — 아직 서비스에 넣지 않는다).
    Result<void> MakeChunks(SoundGraphClipStream& entry,
                            SoundGraphClipStreamingHost* host) noexcept;

    Allocator& allocator_;
    // 소유 목록이다(제어 쪽만 본다).
    Array<UniquePtr<SoundGraphClipStream>> owned_;
    // AudioRT가 보는 목록의 첫 항목이다(제어 쪽이 Release로 바꾼다).
    SoundGraphClipStream* head_ = nullptr;
};

} // namespace rocks::soundgraph
