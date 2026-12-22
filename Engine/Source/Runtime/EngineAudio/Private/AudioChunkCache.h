#pragma once

#include <Audio/AudioChunkSource.h>
#include <AudioAssets/SoundStreamData.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <EngineAudio/AudioControlStats.h>
#include <Platform/Sync.h>
#include <Platform/Sync/RealtimeWakeSignal.h>

// sidecar 청크 캐시다(Docs/Design/AudioSystem 3.46.4·3.46.9절, UE FCachedAudioStreamingManager·
// FAudioChunkCache 대응). 엔진에 하나이고 키 = (SoundStreamData::Serial(), 청크 번호)다. 같은
// 데이터를 쓰는 재생은 청크를 공유한다. 청크 0은 SoundStreamData에 상주하므로 캐시에 오지 않는다.
//
// - 얻기(Acquire): Ready면 사용 pin을 쥐고 payload를 준다. 없으면 SoundStreamedPayload::Read를 내고
//   Pending이다(기다리는 동안에도 사용 pin을 쥔다 — 실패가 기다리던 재생에 보인다). 이미 쥔 항목은
//   Poll로 본다. Release가 pin을 놓는다.
// - 미리 읽기(Prefetch): Normal 우선순위로 읽고 미리 읽기 pin 하나를 쥔다(ConvertPrefetch로 사용
//   pin이 된다).
// - 상한: 새 버퍼가 상한을 넘으면 pin 없는 Ready를 LRU 순으로 내보낸다. 그래도 넘으면 재생에 필요한
//   얻기는 넘어 할당하고(초과 byte를 센다), 미리 읽기는 거부한다(denials).
// - 완료 callback(에셋 worker 또는 그 자리)은 결과를 정하고 깨우기 신호를 울린다.
// - Shutdown: 새 요청을 막고, 진행 읽기를 Cancel한 뒤 모든 callback을 기다리고(조건 변수), 버퍼와
//   payload 참조를 놓는다.
//
// 스레드: 모든 공개 함수는 아무 스레드(AudioRT 제외 — 잠금·할당). payload의
// Read·Cancel·SetPriority와 노드 해제는 잠금 밖에서 한다(callback이 그 자리에서 불릴 수 있고,
// 마지막 payload 참조 해제는 에셋 잠금을 잡는다).
//
// 사용 예(재생 작업마다 CachedAudioChunkSource가 쓴다):
//   const audio::AudioChunkAcquire got = cache.Acquire(data, 3,
//   audio::AudioChunkUrgency::Playback);
//   ... got.status가 Ready면 got.payload를 디코드하고, 끝나면 cache.Release(data, 3).
//
// 시험(AudioChunkCacheTests)이 두 클래스를 직접 쓰므로 export한다(BuildTargets BS8d5 — Modular
// 시험용 내부 export).
namespace rocks {

class ROCKS_ENGINEAUDIO_API AudioChunkCache {
public:
    // limitBytes가 0이면 InvalidArgument다. wake는 완료 뒤 울리는 깨우기 신호(디코드 서비스 —
    // null이면 울리지 않는다)이고 Shutdown까지 살아야 한다(Shutdown이 놓는다). allocator는 다른
    // 스레드의 해제를 지원해야 하고, Retain 토큰이 캐시 객체를 연장하므로 토큰을 쥔 clip이 모두
    // 놓일 때까지(AssetManager 파괴까지) 살아야 한다.
    [[nodiscard]] static Result<SharedPtr<AudioChunkCache>>
    TryCreate(Allocator& allocator, uint64 limitBytes, platform::RealtimeWakeSignal* wake) noexcept;

    AudioChunkCache(Allocator& allocator, uint64 limitBytes,
                    platform::RealtimeWakeSignal* wake) noexcept;
    AudioChunkCache(const AudioChunkCache&) = delete;
    AudioChunkCache& operator=(const AudioChunkCache&) = delete;
    // Shutdown을 부른다.
    ~AudioChunkCache() noexcept;

    // data의 index 청크를 얻는다(index ≥ 1 — 청크 0은 data.Chunk0()). Ready·Pending이면 사용 pin을
    // 쥔다. Failed는 pin이 없다(error: 읽기 오류, 할당 실패 OutOfMemory, Shutdown 뒤 ShuttingDown,
    // sidecar가 아닌 data·범위 밖 InvalidArgument).
    audio::AudioChunkAcquire Acquire(const SharedPtr<const SoundStreamData>& data, uint32 index,
                                     audio::AudioChunkUrgency urgency) noexcept;

    // 이미 사용 pin을 쥔 항목의 상태를 본다(pin을 더하지 않는다). Pending이면 urgency로 우선순위를
    // 올린다.
    audio::AudioChunkAcquire Poll(const SoundStreamData& data, uint32 index,
                                  audio::AudioChunkUrgency urgency) noexcept;

    // 사용 pin 하나를 놓는다.
    void Release(const SoundStreamData& data, uint32 index) noexcept;

    // pin 없이 index 청크의 Ready 항목이 있는지다(청크 0은 상주라 늘 참 — FailIfNotReady 검사,
    // 3.46.11절). 그 순간의 값이다(곧 내보내질 수 있다).
    bool IsReady(const SoundStreamData& data, uint32 index) const noexcept;

    // pin 없이 index 청크의 항목이 읽기 실패(Failed)인지다(박자 재생 확정 — 3.52.4절).
    bool IsFailed(const SoundStreamData& data, uint32 index) const noexcept;

    // 미리 읽기다. pin이 참이면 미리 읽기 pin 하나를 쥐고 true를 돌려준다(그 뒤 ConvertPrefetch나
    // ReleasePrefetch로 놓는다). 거부(상한)·실패·Shutdown 뒤는 false다(pin 없음).
    bool Prefetch(const SharedPtr<const SoundStreamData>& data, uint32 index, bool pin) noexcept;

    // 미리 읽기 pin을 사용 pin으로 바꾸고 상태를 본다(Poll과 같다).
    audio::AudioChunkAcquire ConvertPrefetch(const SoundStreamData& data, uint32 index,
                                             audio::AudioChunkUrgency urgency) noexcept;

    // 미리 읽기 pin 하나를 놓는다.
    void ReleasePrefetch(const SoundStreamData& data, uint32 index) noexcept;

    // 청크를 고정한다(RetainOnLoad — 3.46.10절). 없으면 Normal 우선순위로 읽기를 내고 상한을 넘어
    // 할당할 수 있다. 고정한 Ready 항목은 내보내기·Trim에서 빠진다. 돌려준 토큰의 소멸이 고정을
    // 푼다(Shutdown 뒤면 아무 일도 하지 않는다 — 토큰이 캐시 객체를 쥔다). 오류: 실패 항목의 error,
    // 할당 실패 OutOfMemory, Shutdown 뒤 ShuttingDown, sidecar가 아닌 data·범위 밖 InvalidArgument.
    [[nodiscard]] Result<SharedPtr<SoundStreamRetention>>
    Retain(const SharedPtr<const SoundStreamData>& data, uint32 index) noexcept;

    // 주인 없는 항목을 지운다(제어 묶음마다 — 3.46.10절): pin·고정·IO가 없고 만든 데이터가 이미
    // 사라진 Ready 항목. 노드·payload 참조는 잠금 밖에서 놓는다.
    void Trim() noexcept;

    // 새 요청을 막고 진행 읽기를 모두 취소·회수한 뒤 버퍼·payload 참조를 놓는다(멱등). 쥔 pin이
    // 남아 있어도 놓는다(오디오 종료 순서 5단계 — 재생 작업은 이미 회수됐다).
    // 계약: 부르기 전에 다른 호출자(얻기·Poll·미리 읽기를 부르는 서비스·제어 스레드)가 모두 멈춰야
    // 한다(종료 순서 3·4단계). 진행 중인 제출자·IO 핀이 남아 있으면 assert다. Shutdown 뒤의
    // 얻기·미리 읽기는 ShuttingDown, Release·Stats는 안전하다(항목이 없다).
    void Shutdown() noexcept;

    AudioChunkCacheStats Stats() const noexcept;

private:
    enum class EntryState : uint8 {
        Loading,
        Ready,
        Failed
    };

    struct Entry {
        Entry* next = nullptr;
        uint64 serial = 0;
        uint32 index = 0;
        EntryState state = EntryState::Loading;
        ErrorCode error = ErrorCode::None;
        SharedPtr<SoundStreamedPayload> payload;
        uint64 offset = 0;
        uint32 bytes = 0;
        uint8* buffer = nullptr;
        uint32 usePins = 0;
        uint32 prefetchPins = 0;
        uint32 ioPins = 0;
        // Retain 고정 수와 생성 번호다(토큰이 같은 항목만 푼다 — 3.46.10절).
        uint32 retains = 0;
        uint64 generation = 0;
        // 항목을 만든 데이터다(주인 없는 항목 판정 — Trim).
        WeakPtr<const SoundStreamData> source;
        uint64 lastUse = 0;
        SoundReadPriority priority = SoundReadPriority::Normal;
        // 제출된(손잡이를 받은) 우선순위다.
        SoundReadPriority submitted = SoundReadPriority::Normal;
        SoundPayloadRead handle;
        // Read를 부르는 중이다(손잡이를 아직 두지 못했다).
        bool submitting = false;
        // 완료 callback이 왔다(즉시 실패도 참 — 진행 읽기가 없다).
        bool completed = false;
        // Shutdown이 Cancel을 불렀다.
        bool cancelRequested = false;
        // bytes가 usedBytes에 들어 있다.
        bool charged = false;
        AudioChunkCache* owner = nullptr;
    };

    // 잠금 밖에서 놓을 것들이다(뗀 노드 목록과 손잡이 하나).
    struct Graveyard {
        Entry* entries = nullptr;
        SoundPayloadRead handle;
    };

    class Retention;

    static void OnRead(void* context, ErrorCode error) noexcept;

    Entry* Find(uint64 serial, uint32 index) noexcept;
    // 새 항목을 만들어 목록에 넣고 byte를 예약한다(상한을 넘으면 내보낸다). overcommit이 거짓이고
    // 내보내도 모자라면 null(거부 — denials)이다. 할당 실패는 failure에 OutOfMemory를 두고
    // null이다.
    Entry* Insert(const SharedPtr<const SoundStreamData>& data, uint32 index, bool overcommit,
                  ErrorCode& failure, Graveyard& graveyard) noexcept;
    // 상한 밑이 될 때까지 pin 없는 Ready를 LRU 순으로 뗀다.
    void Evict(uint64 needed, Graveyard& graveyard) noexcept;
    // 목록에서 떼어 graveyard에 넣는다(byte를 돌려준다).
    void Remove(Entry& entry, Graveyard& graveyard) noexcept;
    // 실패 항목이고 지울 수 있으면 뗀다(Ready는 LRU 내보내기만 지운다).
    void Collect(Entry& entry, Graveyard& graveyard) noexcept;
    bool IsRemovable(const Entry& entry) const noexcept;
    // 내보내기·Trim이 지울 수 있는 Ready 항목이다(IsRemovable이고 고정이 없다).
    bool IsEvictable(const Entry& entry) const noexcept;
    // 고정 하나를 내린다(토큰 소멸 — 같은 키·같은 생성 번호인 항목만).
    void Unretain(uint64 serial, uint32 index, uint64 generation) noexcept;
    void Unlink(Entry& entry) noexcept;
    void UpdateOvercommit() noexcept;
    // 잠금 안에서 만든 항목의 버퍼를 할당하고 Read를 낸다(잠금 밖에서 부른다).
    void Submit(Entry& entry) noexcept;
    // Pending 항목의 우선순위를 올린다(잠금을 잠깐 놓고 SetPriority를 부른다).
    void Raise(Entry& entry, SoundReadPriority priority, platform::LockOwner<platform::Mutex>& lock,
               Graveyard& graveyard) noexcept;
    // IO 핀을 내린 뒤: 완료됐고 핀이 0이면 손잡이를 graveyard로 옮기고 지울 수 있으면 뗀다.
    void AfterIo(Entry& entry, Graveyard& graveyard) noexcept;
    // 사용 byte를 돌려준다(charged면).
    void Discharge(Entry& entry) noexcept;
    audio::AudioChunkAcquire Describe(const Entry& entry) const noexcept;
    // 잠금 밖에서 노드·손잡이를 놓는다(allocator만 쓴다 — 캐시가 사라진 뒤여도 된다).
    static void Bury(Allocator& allocator, Graveyard& graveyard) noexcept;

    Allocator& allocator_;
    // 자기 공유 참조의 관찰자다(Retain 토큰이 캐시를 쥔다 — TryCreate가 둔다).
    WeakPtr<AudioChunkCache> self_;
    platform::RealtimeWakeSignal* wake_ = nullptr;
    mutable platform::Mutex mutex_;
    platform::ConditionVariable settled_;
    Entry* head_ = nullptr;
    uint64 tick_ = 0;
    // 마지막으로 준 항목 생성 번호다.
    uint64 generations_ = 0;
    // 완료를 기다리는 읽기 수(submitting 또는 completed 아님)다.
    uint32 inFlight_ = 0;
    // Read를 부르는 중인 제출자 수다(Shutdown이 기다린다).
    uint32 submitting_ = 0;
    bool shutDown_ = false;
    AudioChunkCacheStats stats_;
};

// 재생 작업 하나의 청크 공급자다(3.46.4절 CachedAudioChunkSource). 청크 0은 data.Chunk0()이고
// 나머지는 캐시다. 쥔 pin을 기록하고 소멸 때 모두 놓는다(제어 스레드 — 서비스 반납 뒤).
class ROCKS_ENGINEAUDIO_API CachedAudioChunkSource final : public audio::AudioChunkSource {
public:
    CachedAudioChunkSource(SharedPtr<AudioChunkCache> cache,
                           SharedPtr<const SoundStreamData> data) noexcept;
    CachedAudioChunkSource(const CachedAudioChunkSource&) = delete;
    CachedAudioChunkSource& operator=(const CachedAudioChunkSource&) = delete;
    ~CachedAudioChunkSource() noexcept override;

    audio::AudioChunkAcquire TryAcquire(uint32 index,
                                        audio::AudioChunkUrgency urgency) noexcept override;
    // TryAcquire가 Ready나 Pending을 준 청크의 pin을 놓는다(쥐지 않은 청크면 아무것도 하지 않는다).
    void Release(uint32 index) noexcept override;
    void Prefetch(uint32 index) noexcept override;
    void CancelPrefetch(uint32 index) noexcept override;

private:
    // 쥔 pin 기록의 상한이다: 연 청크, 기다리는 다음 청크, 미리 읽기, loop 이음매의 시작 청크.
    static constexpr uint32 MaxHeldPins = 4;

    struct Held {
        uint32 index = 0;
        bool prefetch = false;
        bool used = false;
    };

    Held* FindHeld(uint32 index) noexcept;
    bool AddHeld(uint32 index, bool prefetch) noexcept;
    void RemoveHeld(Held& held) noexcept;

    SharedPtr<AudioChunkCache> cache_;
    SharedPtr<const SoundStreamData> data_;
    Held held_[MaxHeldPins];
};

} // namespace rocks
