#pragma once

#include <Audio/AudioPlatformData.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>

// 스트림 생산자가 청크 payload를 얻는 인터페이스다(Docs/Design/AudioSystem 3.40.2·3.46.9절). 상주
// byte 구현(ResidentAudioChunkSource)과 엔진의 청크 캐시 구현(EngineAudio CachedAudioChunkSource —
// sidecar·비동기 IO)이 있다.
//
// 계약:
// - Ready가 준 payload는 검증된 것이다(크기·SHA-256 — VerifyAudioChunk). 생산자는 다시 보지 않는다.
// - payload는 Release(index)할 때까지 산다(디코더 BeginChunk의 "청크를 다 낼 때까지 산다" 계약).
// - Pending은 "아직 없다"이고 생산자는 그 Pump에서 더 쓰지 않는다(다음 Pump에서 다시 묻는다).
// - Failed는 그 스트림의 실패다(error가 원인 — 손상 CorruptData, IO 오류 등).
//
// 사용 예:
//   const AudioChunkAcquire got = source.TryAcquire(index, AudioChunkUrgency::Playback);
//   if (got.status == AudioChunkStatus::Ready) { decoder.BeginChunk(chunk, got.payload, start); }
//   ... 청크를 다 낸 뒤 source.Release(index);
//
// 스레드: 작업이 서비스에 있는 동안은 디코드 서비스 스레드 하나가 쓴다. 서비스는 작업을 반납하기
// 전에 청크를 놓는다(AudioStreamDecoder::ReleaseChunk). 넘기기 전·반납 뒤에는 제어 쪽이 쓴다.
namespace rocks::audio {

enum class AudioChunkStatus : uint8 {
    Ready,
    Pending,
    Failed
};

// 얻기의 급함이다(3.46.4절 — 읽기 우선순위를 정한다). Prepare: 재생 전 준비(준비 티켓 — 3.46.11절,
// Normal 우선순위, 재생 필요 읽기라 상한을 넘어 할당). Playback: 디코더가 지금 필요한 청크(시작 전
// 시작 수위 대기 포함). Starving: voice가 시작한 뒤 링의 읽을 frame이 시작 수위 밑인데 청크가 아직
// 없다(UE 굶음 승격).
enum class AudioChunkUrgency : uint8 {
    Prepare,
    Playback,
    Starving
};

struct AudioChunkAcquire {
    AudioChunkStatus status = AudioChunkStatus::Failed;
    Span<const uint8> payload{};
    ErrorCode error = ErrorCode::None;
};

class ROCKS_AUDIO_API AudioChunkSource {
public:
    virtual ~AudioChunkSource() = default;

    // index 청크의 검증된 payload를 얻는다. index가 청크 수 이상이면 Failed(InvalidArgument)다.
    // urgency는 아직 없는 청크의 읽기 우선순위다(상주 구현은 무시한다).
    virtual AudioChunkAcquire TryAcquire(uint32 index, AudioChunkUrgency urgency) noexcept = 0;

    // TryAcquire가 Ready로 준 청크를 놓는다. Pending을 받은 청크를 기다리지 않기로 했을 때도 부른다
    // (구현이 그동안 쥔 것을 놓는다).
    virtual void Release(uint32 index) noexcept = 0;

    // 곧 필요할 청크를 미리 청한다(상주 구현은 아무것도 하지 않는다).
    virtual void Prefetch(uint32 index) noexcept = 0;

    // Prefetch한 청크가 필요 없게 됐다. 아직 TryAcquire로 바꾸지 않은 미리 읽기만 놓는다(상주
    // 구현은 아무것도 하지 않는다).
    virtual void CancelPrefetch(uint32 index) noexcept = 0;
};

// 상주 byte 구현이다. view는 payload 전체를 가져야 하고(HasAllPayload), 모든 청크가 이미 검증돼
// 있어야 한다(VerifyAllAudioChunks — 로드 때 한 번). view의 byte는 이 객체보다 오래 살아야 한다.
class ROCKS_AUDIO_API ResidentAudioChunkSource final : public AudioChunkSource {
public:
    explicit ResidentAudioChunkSource(const AudioPlatformDataView& view) noexcept : view_(view) {
    }

    AudioChunkAcquire TryAcquire(uint32 index, AudioChunkUrgency urgency) noexcept override;

    void Release(uint32 index) noexcept override {
        (void)index;
    }

    void Prefetch(uint32 index) noexcept override {
        (void)index;
    }

    void CancelPrefetch(uint32 index) noexcept override {
        (void)index;
    }

private:
    AudioPlatformDataView view_;
};

} // namespace rocks::audio
