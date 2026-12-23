#pragma once

#include <Audio/AudioChunkSource.h>
#include <Core/Memory/UniquePtr.h>
#include <Platform/Sync/RealtimeWakeSignal.h>

// 청크 전달기다(Docs/Design/AudioSystem 3.60.4a절). AudioRT에서 디코드하는 재생기(SoundGraph Clip
// Player)가 잠그고 할당하는 공급자(엔진 청크 캐시)의 청크를 기다림 없이 받게 한다. AudioRT는 원하는
// 청크를 칸에 적고, 디코드 서비스 스레드가 뒤 공급자에게서 얻어 칸에 둔다.
//
// - 칸 상태는 원자값 하나다. Free·Ready·Failed면 AudioRT가, Requested·Releasing이면 서비스가 칸을
//   쓴다. 기다리는 요청을 버리는 것과 결과를 두는 것은 둘 다 Requested에서 CAS라 하나만 이긴다.
// - 청크 0은 만들 때 받은 상주 byte다(요청하지 않는다).
// - Release는 "쓰지 않음"만 적는다. 같은 청크를 곧 다시 열면(loop 설정 변경) 바로 Ready다.
//   쓰지 않는 칸은 다음 Prefetch나 ReleaseUnused가 돌려준다.
//
// 사용 예:
//   제어 쪽: AudioChunkRelay relay(Move(source), chunkCount, chunk0, &service.WakeSignal());
//            (void)service.AddRelay(relay);
//   AudioRT: decoder->Pump(ring);     // desc.chunks = &relay — 아직 없으면 Pending
//   제어 쪽: service.RemoveRelay(relay);   // 그 뒤 부순다
//
// 스레드: AudioChunkSource 함수·ReleaseUnused·HeldSlots는 디코더를 쓰는 스레드 하나(AudioRT — 할당·
// 잠금·대기 없음), Service는 서비스 스레드 하나다. 생성·소멸은 둘 다 쓰지 않을 때 제어 쪽이 한다.
namespace rocks::audio {

class ROCKS_AUDIO_API AudioChunkRelay final : public AudioChunkSource {
public:
    // 칸 수다. 여는 청크·기다리는 다음 청크·미리 읽기·놓는 중인 청크 하나씩이다. 뒤 공급자가 이만큼
    // 동시에 쥘 수 있어야 한다.
    static constexpr uint32 SlotCount = 4;

    // source는 뒤 공급자(null이면 안 된다), firstChunk는 청크 0 payload(전달기보다 오래 산다),
    // wake는 요청 뒤 울리는 서비스 깨우기 신호(null이면 울리지 않는다)다.
    AudioChunkRelay(UniquePtr<AudioChunkSource> source, uint32 chunkCount,
                    Span<const uint8> firstChunk, platform::RealtimeWakeSignal* wake) noexcept;
    AudioChunkRelay(const AudioChunkRelay&) = delete;
    AudioChunkRelay& operator=(const AudioChunkRelay&) = delete;
    ~AudioChunkRelay() noexcept override;

    // --- AudioRT ---

    AudioChunkAcquire TryAcquire(uint32 index, AudioChunkUrgency urgency) noexcept override;
    void Release(uint32 index) noexcept override;
    void Prefetch(uint32 index) noexcept override;
    void CancelPrefetch(uint32 index) noexcept override;

    // 쓰지 않는 칸을 모두 돌려준다(재생이 멈췄다). 디코더가 연 청크는 먼저 Release해야 한다.
    void ReleaseUnused() noexcept;

    // 비어 있지 않은 칸 수다(서비스가 아직 놓지 않은 칸 포함 — 진단·시험).
    uint32 HeldSlots() const noexcept;

    // --- 서비스 스레드 ---

    // 바뀐 칸과 읽기를 기다리는 칸을 처리한다. 할 일이 없으면 원자값 하나만 읽는다. 읽기를 기다리는
    // 칸이 남았으면 true다(곧 다시 불러야 한다 — 아니면 다음 요청의 깨우기 신호까지 부를 일이
    // 없다).
    bool Service() noexcept;

private:
    enum class SlotState : uint32 {
        Free,
        Requested,
        Ready,
        Failed,
        Releasing
    };

    struct Slot {
        // SlotState다(원자값).
        uint32 state = 0;
        // 요청의 급함이다(원자값 — 0은 미리 읽기, 그 위는 AudioChunkUrgency + 1).
        uint32 urgency = 0;
        uint32 index = 0;
        ErrorCode error = ErrorCode::None;
        Span<const uint8> payload{};
        // 디코더가 열어 쓰는 중이다(AudioRT만 쓴다).
        bool used = false;
        // 뒤 공급자에서 쥔 것이다(서비스만 쓴다).
        bool acquired = false;
        bool prefetched = false;
    };

    static SlotState StateOf(const Slot& slot) noexcept;
    // index의 칸이다(Free가 아닌 것 — 없으면 null).
    Slot* Find(uint32 index) noexcept;
    // 빈 칸에 요청을 넣는다. 빈 칸이 없으면 쓰지 않는 칸을 돌려주기 시작한다. 요청은 디코더가
    // 다음에 다시 물을 때 들어간다.
    void Request(uint32 index, uint32 urgency) noexcept;
    // 칸을 서비스에 돌려준다.
    void Drop(Slot& slot) noexcept;
    void DropUnused(uint32 keep) noexcept;
    void Notify() noexcept;

    UniquePtr<AudioChunkSource> source_;
    Span<const uint8> firstChunk_;
    platform::RealtimeWakeSignal* wake_ = nullptr;
    uint32 chunkCount_ = 0;
    // AudioRT가 칸을 바꿨다(원자값 — 서비스가 0으로 되돌린다).
    uint32 dirty_ = 0;
    // 뒤 공급자의 읽기를 기다리는 칸이 있다(서비스만 쓴다).
    bool loading_ = false;
    Slot slots_[SlotCount];
};

} // namespace rocks::audio
