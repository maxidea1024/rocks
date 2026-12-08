#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Delegate.h>
#include <Object/RuntimeTypeOps.h>

namespace rocks {

class ScriptRuntime;

namespace sparks {
struct VmBuffer;
} // namespace sparks

namespace detail {

// 엔진 Event의 session 구독 표다(Docs/Design/ScriptRuntime/13-EI3c-EI3d.ko.md d1-D4·d1-D5). VM 연결
// 통지(ScriptHost 연결 통지 → ScriptRuntime)로 (발행자, 묶음)마다 구독 하나를 연다 — 연결 수
// 0 → 1에서 subscribe, 1 → 0에서 unsubscribe. 구독이 Busy였거나 엔진이 항목을 지웠으면(발행자
// Clear·논리 파괴·회수) 칸을 수리 대기로 두고 스크립트 단계 경계에서 다시 구독하거나(발행자가
// 살아 있음) 그 발행자의 연결을 VM에서 지운다(죽음·파괴 대기 — 진입의 전달이 끝난 뒤).
//
// 이 묶음은 runtime과 따로 할당한다: 엔진 항목(구독자 state)이 이 묶음을 가리키고 발행자의 지연
// 회수는 runtime보다 늦을 수 있다. Close가 남은 구독을 다시 끊고 닫힘을 켠 뒤, 남은 항목이 0이면
// 바로, 아니면 마지막 release가 묶음을 해제한다(allocator와 이 모듈 코드는 그때까지 살아 있어야
// 한다 — 엔진 모듈 내리기는 Registry 종료 뒤다). Registry 소유 스레드에서만 쓴다.
class ScriptEventLinks final {
public:
    // 실패: 할당 실패(OutOfMemory). owner보다 오래 살 수 있다(위).
    static Result<ScriptEventLinks*> Create(Allocator& allocator, ScriptRuntime& owner) noexcept;

    // owner의 소멸이 부른다: 남은 구독을 끊고(실패는 Warning — 죽은 항목은 발행자 정리가 지운다)
    // 닫는다. 이 호출 뒤 links는 해제되었을 수 있다(쓰지 않는다).
    void Close() noexcept;

    // VM 연결 통지다(13장 d1-D3). Connected 실패: 할당 실패(VM Connect의 실패가 된다), 묶음이
    // 아닌 id(InvalidArgument — host·VM 계약 위반, Error 로그). 그 밖의 구독 실패는 칸 상태로
    // 받는다(수리 대기·없음 — 연결은 남는다).
    Result<void> Connected(uint64 publisher, uint64 binding) noexcept;
    void Disconnected(uint64 publisher, uint64 binding) noexcept;

    // 스크립트 단계의 VM 진입 앞이다: 버림 Warning 표지를 내리고 살아 있는 발행자의 수리 대기
    // 칸을 다시 구독한다(죽은 발행자의 정리는 진입 뒤 — 이월된 마지막 항목이 먼저 전달된다).
    void BeginStage() noexcept;
    // 바깥 진입 끝(전달·통지 뒤)이다: 수리 대기 칸을 다시 구독하거나 죽은 발행자의 연결을 지운다.
    void EndEntry() noexcept;

    // 쓰는 칸 수다(구독 중·수리 대기·없음 — 진단, CloseSession 뒤에는 0이어야 한다).
    usize LiveSlots() const noexcept {
        return liveSlots_;
    }

    // 수리 대기 칸 수다(진단).
    uint32 RepairSlots() const noexcept {
        return repairCount_;
    }

    // host가 전달하지 못하고 버린 엔진 발행 수다(인자 복사·변환 실패 — 누적, 진단. VM 상한으로
    // 버린 것은 VmSession::DroppedNativeEvents).
    uint64 DroppedDeliveries() const noexcept {
        return droppedDeliveries_;
    }

    ScriptEventLinks(Allocator& allocator, ScriptRuntime& owner) noexcept;
    ~ScriptEventLinks() noexcept = default;

    ScriptEventLinks(const ScriptEventLinks&) = delete;
    ScriptEventLinks& operator=(const ScriptEventLinks&) = delete;

private:
    enum class SlotState : uint8 {
        Free,       // 빈 칸(빈 목록)
        Pending,    // subscribe 중(더하기 안)
        Subscribed, // 엔진 항목이 있다
        Repair,     // 엔진 항목이 없다 — 단계 경계에서 다시 구독하거나 연결을 지운다
        None        // 구독 계약 위반(Error 로그) — 다시 시도하지 않는다
    };

    struct Slot {
        uint64 publisher = 0;
        uint64 binding = 0;
        DelegateHandle handle;
        uint32 connections = 0;
        uint32 generation = 0;
        uint32 next = 0; // 같은 발행자의 다음 칸, 또는 빈 목록의 다음 칸
        SlotState state = SlotState::Free;
    };

    struct LostLink {
        uint64 publisher = 0;
        uint64 binding = 0;
    };

    static constexpr uint32 NoSlot = ~uint32{0};

    static uint64 KeyOf(uint32 index, uint32 generation) noexcept {
        return (static_cast<uint64>(index) << 32) | generation;
    }

    static void Destroy(ScriptEventLinks* links) noexcept;
    static bool AliveThunk(const void* state, uint64 key) noexcept;
    static void DeliverThunk(void* state, uint64 key, const void* frame, ErrorCode error) noexcept;
    static void ReleaseThunk(void* state, uint64 key) noexcept;

    // key가 지금 구독 중인 칸이면 그 번호, 아니면 NoSlot이다.
    uint32 Match(uint64 key) const noexcept;
    uint32 FindSlot(uint64 publisher, uint64 binding) const noexcept;
    void Unlink(uint32 index) noexcept;
    void FreeSlot(uint32 index) noexcept;
    void SetState(uint32 index, SlotState next) noexcept;
    // 칸의 구독을 연다(그동안 Pending): 성공 Subscribed, Busy·StaleHandle·Destroyed는 Repair, 할당
    // 실패는 상태를 되돌리고 OutOfMemory를 돌려준다, 그 밖은 None(Error 로그). 돌려주는 값은
    // subscribe 오류다.
    ErrorCode Subscribe(uint32 index) noexcept;
    void Repair(bool dropLost) noexcept;
    void Deliver(uint64 key, const void* frame, ErrorCode error) noexcept;
    // count면 이 표의 버림 수에 더한다(VM이 버린 것은 VM이 센다).
    void NoteDrop(const char* what, ErrorCode error, bool count = true) noexcept;

    Allocator* allocator_;
    ScriptRuntime* owner_; // 닫히면 null
    Array<Slot> slots_;
    HashMap<uint64, uint32> heads_; // 발행자 → 첫 칸
    uint32 freeHead_ = NoSlot;
    usize liveSlots_ = 0;
    uint32 repairCount_ = 0;
    usize outstanding_ = 0; // release를 기다리는 엔진 항목(넘긴 구독자) 수
    bool warnedInStage_ = false;
    uint64 droppedDeliveries_ = 0;
    uint64 vmDroppedSeen_ = 0; // 마지막으로 알린 VM 버림 수
    // 전달 변환 작업 칸(재진입 없음 — deliver는 VM을 실행하지 않는다)과 수리의 정리 목록이다.
    Array<uint64> scalars_;
    Array<uint64> refs_;
    Array<sparks::VmBuffer*> buffers_;
    Array<LostLink> lost_;
};

} // namespace detail

} // namespace rocks
