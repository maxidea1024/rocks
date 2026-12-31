#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <SparksVm/Vm.h>
#include <SparksVm/VmHost.h>

// Sparks 실행 단위(session)다(Docs/Design/SparksRuntime.ko.md 2절·2.2절, LC6a). instance(host
// 객체에 붙은 Sparks 클래스 instance)의 필드 저장소와 실행 문맥 하나를 가진다. Sparks 클래스 필드의
// GETF·SETF는 session의 instance 저장소를 직접 쓴다(필드 로컬 묶음 — R2).
//
// 사용 예:
//   VmSession session(allocator, &host);
//   session.AddModule(linked);
//   auto instance = session.CreateInstance(handle, linked, classIndex, init);
//   auto enabled = session.RunHook(instance.Value(), BytecodeHookKind::Enable, {}, {});
//   session.Detach(instance.Value());
//
// 재진입: 실행 중(handler·hook의 native 호출 안)에 host가 부를 수 있는 진입은 Emit·RequestEnabled·
// RequestDestroy(항목·요청만 넣고 전달·적용은 바깥 진입이 한다), spawn 범위의 진입(BeginSpawn),
// 동기 호출 CallSync(중첩 진입)다. 그 밖의 진입은 실행 중이면 InvalidArgument다(LC6b 리뷰 B4 —
// 활성 전환·파괴의 지연 적용은 LC6d).

namespace rocks::sparks {

namespace detail {
class VmLibrary;
} // namespace detail

// session 예산이다(SparksRuntime 2.6절 — SL 9.3절 기본값, 논리 단위). host가 session을 만들 때
// 프로젝트 설정으로 정한다(실행 중에는 바꾸지 않는다 — 시험은 SetBudgets로 줄인다).
struct VmSessionBudgets {
    uint64 fragmentInstructions = 1000000;            // 실행 조각(호출·재개)마다
    uint64 teardownInstructions = 100000;             // Disable·Destroy hook
    uint32 callDepth = 256;                           // frame(하위 실행은 바깥 frame 포함)
    uint64 sessionMemory = uint64(512) * 1024 * 1024; // 실행 문맥 ledger byte
    uint64 instanceMemory = uint64(16) * 1024 * 1024; // instance 필드가 직접 쥔 버퍼 byte
    uint32 connectionsPerInstance = 4096;             // 구독 연결(구독 instance마다)
    uint32 connectionsPerSession = 1048576;
    uint32 executionsPerInstance = 256; // 정지 실행(동시 실행·대기)
};

// 동기 호출(CallSync)이 담는 반환 slot 수 상한이다(verifier의 값 하나 slot 상한과 같다 —
// BytecodeFile.cpp가 static_assert로 묶는다).
inline constexpr uint32 VmSyncMaxReturnSlots = 18;

// 동기 호출(VmSession::CallSync — ScriptRuntime 43장 33.9절 e10c-D1)의 결과다. call은 실행 결과이고
// (격리면 call.skipped), call.outcome이 Returned일 때만 slots가 0이 아닐 수 있다. bank가 Buf면
// buffers 앞 slots개가 참조 하나씩을 쥔다 — 호출자가 VmSession::ReleaseSyncResult로 놓는다. 그
// 밖에는 values 앞 slots개가 Scalar·Ref 원시 값이다. 복사는 참조를 더하지 않는다: 사본 가운데
// 하나만 ReleaseSyncResult한다(나머지 사본의 buffers는 그 뒤 쓰지 않는다).
struct VmSyncResult {
    VmCallResult call;
    uint32 bank = 0;  // 반환 bank(BytecodeBank)
    uint32 slots = 0; // 반환 slot 수(값 없음 0)
    uint64 values[VmSyncMaxReturnSlots] = {};
    VmBuffer* buffers[VmSyncMaxReturnSlots] = {};
};

// instance 쓰기 bit 단어 하나의 bit 수다(SparksReload K5 — slot별 "spawn 뒤 쓰기 있음").
inline constexpr usize VmWrittenWordBits = 64;

// 상태 변화 기록(VmStateChanges)이 담는 instance 수다. 넘친 기록은 수만 남는다.
inline constexpr uint32 VmSessionMaxStateChanges = 64;

// 진입들이 Tick 중지·격리로 바꾼 instance 기록이다(ScriptRuntime 12장 15절 b2-D5 — host가 그
// 객체의 외부 Tick 등록을 뺀다). handles는 instance handle(VM Ref 값 — attach 때 host가 준 값)이고
// 앞 count개가 유효하다. overflowed는 배열이 차서 버린 기록 수다(0이 아니면 host가 StateOf로 붙은
// instance를 모두 훑는다).
struct VmStateChanges {
    uint64 handles[VmSessionMaxStateChanges] = {};
    uint32 count = 0;
    uint64 overflowed = 0;
};

// 초기값 캡처의 component 초안 하나다(ScriptRuntime 12절 EI2f9 f9-D3 — 소유 component 필드
// 초기값의 `NEWC`). host는 등록 때 이것으로 subobject 필드를 대조하고, subobject 기본값 hook에서
// 쓰기(VmComponentWrite)를 재생한다.
struct VmComponentDraft {
    const VmLinkedModule* module = nullptr; // NEWC를 실행한 모듈
    uint32 typeRef = 0;                     // 그 모듈의 Type 참조 번호(NEWC Bx)
    uint64 typeBinding = 0;                 // 그 참조의 host 묶음 번호
    uint64 handle = 0;                      // host가 준 초안 handle(VmHost::ComponentDraftHandle)
    // 초안이 놓였던 instance Ref 자리(VmInitialValues::refs 위치 — 캡처가 0으로 비웠다).
    uint32 refSlot = NoBytecodeIndex;
};

// 초안 필드 쓰기 하나다(초안 handle에 대한 `SETFS/R/B` — 캡처 순서).
struct VmComponentWrite {
    uint32 draft = 0;   // VmInitialValues::components 번호
    uint32 ref = 0;     // 초안 모듈의 Field 참조 번호(SETF EXTRA)
    uint64 binding = 0; // 그 참조의 host 묶음 번호(local이면 0)
    // 같은 모듈 Sparks 클래스 필드다(Sparks component 클래스 — f9d, host 묶음 없음).
    bool local = false;
    uint8 bank = 0;  // Scalar·Ref·Buf
    uint8 slots = 0; // slot 수
    // Scalar·Ref면 componentValues, Buf면 componentBuffers 안 첫 위치다.
    uint32 at = 0;
};

// 한 클래스의 초기값 캡처다(ScriptRuntime SR-D10·9절 — CaptureInitialValues). 저장소 배치는 그
// 클래스 instance와 같다(기반 사슬 전체, 기반 구역 먼저). Buf는 참조를 쥐므로 만든 session의
// ReleaseInitialValues로 놓는다(session보다 먼저). 복사하지 않는다. 소유 component 필드의 초안은
// components·componentWrites다(초안 handle이 놓였던 refs 자리는 0 — EI2f9 f9-D3).
struct VmInitialValues {
    explicit VmInitialValues(Allocator& allocator) noexcept
        : scalars(allocator), refs(allocator), buffers(allocator), components(allocator),
          componentWrites(allocator), componentValues(allocator), componentBuffers(allocator) {
    }

    VmInitialValues(const VmInitialValues&) = delete;
    VmInitialValues& operator=(const VmInitialValues&) = delete;

    const VmLinkedModule* module = nullptr; // 캡처한 클래스(비었으면 null)
    uint32 classIndex = NoBytecodeIndex;
    Array<uint64> scalars;
    Array<uint64> refs;
    Array<VmBuffer*> buffers;
    Array<VmComponentDraft> components;
    Array<VmComponentWrite> componentWrites;
    Array<uint64> componentValues;     // 초안 쓰기의 Scalar·Ref 값
    Array<VmBuffer*> componentBuffers; // 초안 쓰기의 Buf 값(참조를 쥔다)
};

// 초기값 캡처 결과다.
enum class VmCaptureOutcome : uint8 {
    Captured, // 엔진 없이 결정적으로 캡처했다
    NeedsInit // `$init`이 host를 부르거나 fault·비결정이다 — 생성 뒤 RunInit으로 돌린다
};

// 클래스 필드 하나의 instance 저장소 위치다(FieldLocation).
struct VmFieldLocation {
    uint8 bank = 0;  // Scalar·Ref·Buf
    uint8 slots = 0; // slot 수
    uint32 at = 0;   // 그 bank 저장소 안 위치(기반 구역 포함)
};

// 객체 교체 한 쌍이다(VmSession::RemapObjects — host의 VM 객체 값 from을 to로).
struct VmObjectRemap {
    uint64 from = 0;
    uint64 to = 0;
};

// 객체 교체 결과다: 바꾼 Ref 값 수(버퍼 안 포함 — 공유 버퍼는 한 번), 발행자를 바꾼 연결·이벤트
// 대기·큐 항목(발행 큐·native 수신함) 수.
struct VmRemapReport {
    uint32 values = 0;
    uint32 connections = 0;
    uint32 waits = 0;
    uint32 items = 0;
};

// instance에서 꺼낸 쓴 필드 값이다(VmSession::SaveInstanceValues — Docs/Design/ScriptRuntime/
// 28-EI6-Plan.ko.md 32.40절 c4-D2, R3 재생성). session 밖 저장소이고 Buf 값의 참조를 쥔다 —
// ReleaseSavedValues로 놓는다. module은 필드를 선언한 클래스의 링크(보관 때 revision)이고 복원이
// 끝날 때까지 살아 있어야 한다(host가 옛 revision을 놓지 않는다).
struct VmSavedField {
    const VmLinkedModule* module = nullptr;
    uint32 classIndex = NoBytecodeIndex;
    uint32 field = NoBytecodeIndex; // module의 classFields 번호
    uint32 first = 0;               // values 안 첫 slot
};

struct VmSavedValues {
    explicit VmSavedValues(Allocator& allocator) noexcept : fields(allocator), values(allocator) {
    }

    VmSavedValues(const VmSavedValues&) = delete;
    VmSavedValues& operator=(const VmSavedValues&) = delete;
    VmSavedValues(VmSavedValues&&) noexcept = default;
    VmSavedValues& operator=(VmSavedValues&&) noexcept = default;

    Array<VmSavedField> fields;
    // 필드마다 slot 값이다(Scalar·Ref는 값, Buf는 포인터 비트 — 참조를 쥔다).
    Array<uint64> values;
    // 쓰기 bit가 있지만 담지 않은 유지 자원 필드 수다(옛 instance 끝에서 멈춘다).
    uint32 held = 0;
};

// RestoreInstanceValues 결과다(필드 수). moved는 옛 값을 그대로, converted는 Sparks enum·struct
// 배치 변환으로 손실 없이 옮겼고, lost는 소스가 있었지만 형식이 바뀌었거나 변환이 일부를 잃었다.
// held는 보관이 담지 않은 유지 자원 필드, unmatched는 어느 새 필드의 소스도 아닌 보관 필드다.
struct VmRestoreReport {
    uint32 moved = 0;
    uint32 converted = 0;
    uint32 lost = 0;
    uint32 held = 0;
    uint32 unmatched = 0;
};

// 붙은 instance의 저장소다(InstanceStorage — host의 객체 밖 필드 load·store).
struct VmInstanceStorage {
    Span<uint64> scalars;
    Span<uint64> refs;
    Span<VmBuffer*> buffers;
};

// reload의 정지 실행 처리다(Docs/Design/SparksReload.ko.md K6 — SL 12.4절 `ReloadExecutions`).
enum class VmReloadExecutions : uint8 {
    Keep,  // 정지 실행은 이전 revision 코드로 끝까지 간다
    Cancel // 본문이 바뀐(삭제된) 함수를 frame에 가진 실행을 취소한다(Tryout 기본값)
};

// reload 결과다(SparksReload K7). 필드 수는 (instance, 필드) 쌍의 수다.
struct VmReloadReport {
    uint32 modules = 0;   // 바꾼 모듈(묶음의 쌍 — SparksReload 6절 LC7c2b)
    uint32 classes = 0;   // 새 revision 클래스에 대응한 옛 클래스
    uint32 instances = 0; // 새 revision으로 옮긴 instance(기반 사슬에 그 모듈 클래스가 있다)
    uint32 moved = 0;     // 옛 값을 옮긴 필드
    uint32 defaulted = 0; // 새 기본값을 둔 필드(새 필드·쓰지 않은 필드 — R2)
    uint32 lost = 0;      // 형식이 바뀌어 새 기본값을 둔 필드(R2 — 일부만 변환한 필드 포함)
    // Sparks enum·struct 배치가 바뀐 쓴 필드를 손실 없이 변환한 수(ScriptRuntime 29장 32.18절
    // EI6b4c — case 이름·멤버 FieldId 대응).
    uint32 converted = 0;
    uint32 removed = 0;   // 삭제된 필드(R2)
    uint32 cancelled = 0; // 취소한 정지 실행(revision 상한 포함)
    uint32 restarted = 0; // 다시 부른 Start hook
    uint32 previous = 0;  // 이전 revision 코드로 도는 정지 실행
    // 취소된 Start 다시 부르기의 할당 실패(reload는 적용됐다 — 남은 Start는 부르지 않았다).
    ErrorCode restartError = ErrorCode::None;
};

// ApplyReload의 진행 문이다(Docs/Design/ScriptRuntime/28-EI6-Plan.ko.md 32.22절 b5-D2): 임시
// 반영과 연결 다시 풀기에 성공한 뒤·확정 앞에서 proceed(context)를 부른다. ErrorCode::None이면
// 확정하고, 그 밖이면 되돌린 뒤 그 오류로 실패한다. 여러 session을 한꺼번에 바꿀 때(공유 등록 R2)
// gate 안에서 다음 session을 적용해 모두 성공해야 확정하게 한다. gate 안에서는 이 session이 임시
// 반영 상태라 이 session의 실행·VM 호출을 하지 않는다. proceed가 null이면 문이 없다.
//   VmReloadGate gate{[](void* next) noexcept { return ApplyNext(next); }, &state};
//   auto report = session.ApplyReload(plan, gate);
struct VmReloadGate {
    ErrorCode (*proceed)(void* context) noexcept = nullptr;
    void* context = nullptr;
};

// reload 묶음의 한 쌍이다(SparksReload 6절 LC7c2b): session 모듈 old를 새 revision fresh로 바꾼다.
struct VmReloadModule {
    const VmLinkedModule* old = nullptr;
    const VmLinkedModule* fresh = nullptr;
};

// PlanReload의 결과(쌍마다 클래스·필드·handler·함수 대응)다. ApplyReload가 소비한다.
class VmReloadPlan final {
public:
    explicit VmReloadPlan(Allocator& allocator) noexcept
        : allocator_(&allocator), entries_(allocator), leaving_(allocator) {
    }

    VmReloadPlan(const VmReloadPlan&) = delete;
    VmReloadPlan& operator=(const VmReloadPlan&) = delete;

    // 적용할 계획이 있는지다(PlanReload 성공 뒤 ApplyReload 전).
    bool Ready() const noexcept {
        return !entries_.IsEmpty();
    }

private:
    friend class VmSession;

    // 쌍 하나의 대응 테이블이다.
    struct Entry {
        explicit Entry(Allocator& allocator) noexcept
            : classMap(allocator), fieldMap(allocator), handlerMap(allocator), changed(allocator),
              sources(allocator), fate(allocator) {
        }

        const VmLinkedModule* old = nullptr;
        const VmLinkedModule* fresh = nullptr;
        uint32 classes = 0;
        Array<uint32> classMap;   // 옛 클래스 → 새 클래스(없으면 NoIndex)
        Array<uint32> fieldMap;   // 옛 classFields → 옮기는 새 classFields(손실·삭제는 NoIndex)
        Array<uint32> handlerMap; // 옛 handler → 새 handler(없으면 NoIndex)
        Array<uint8> changed;     // 옛 함수: 1이면 본문이 바뀌었거나 삭제됐다
        Array<uint32> sources;    // 새 classFields → 소스 옛 classFields(새 필드는 NoIndex — 5절)
        Array<uint8> fate;        // 옛 classFields: 삭제·옮김·손실·변환(SparksReload 5절, EI6b4c)
    };

    // 적용 전에 떨어질 instance다(PlanReload leaving — 번호와 생성 번호).
    struct Leaving {
        uint32 instance = 0;
        uint64 serial = 0;
    };

    Allocator* allocator_;
    Array<Entry> entries_;
    Array<Leaving> leaving_;
    VmReloadExecutions executions_ = VmReloadExecutions::Cancel;
    uint64 serial_ = 0; // 계획 때 session의 다음 instance 생성 번호(낡은 계획 판정)
};

// trace 관찰이 받는 건너뜀 까닭이다(ScriptRuntime 16장 20.6절 g3-D1).
enum class VmTraceSkip : uint8 {
    BusyHandler,    // `@skipWhileBusy`로 버린 handler·물리 hook(SL 6.1절 SD11)
    ExecutionsFull, // 동시 실행 상한으로 건너뛴 새 실행(SL 9.3절)
    Isolated        // instance 격리(SL 8.3절 — 격리될 때 한 번)
};

// VM 실행의 trace 관찰 함수다(ScriptRuntime 16장 20.6절 g3-D1 — VM은 Core에만 의존하므로 host가
// trace를 쓴다). 모두 noexcept이고 VM 실행 스레드에서 불린다. 관찰 안에서 VM을 다시 부르면 안 된다.
// instance는 VM instance handle이다(없으면 0).
struct VmTraceSink {
    void* context = nullptr;
    // 실행 조각(새 실행 또는 재개) 하나의 시작이다. function은 그 실행의 바닥 frame 함수다.
    void (*segmentBegin)(void* context, uint64 instance, const VmLinkedModule& module,
                         uint32 function) noexcept = nullptr;
    // 조각의 끝이다. result는 조각의 결과다(호출 오류면 null).
    void (*segmentEnd)(void* context, const VmCallResult* result) noexcept = nullptr;
    // fault 진단 테이블에 기록할 때마다다(CascadeLimit 포함).
    void (*fault)(void* context, uint64 instance, const VmFault& fault) noexcept = nullptr;
    // 건너뛴 실행이다(module·function은 건너뛴 함수 — 격리는 null·NoBytecodeIndex).
    void (*skipped)(void* context, uint64 instance, VmTraceSkip reason,
                    const VmLinkedModule* module, uint32 function) noexcept = nullptr;
};

class ROCKS_SPARKSVM_API VmSession final {
public:
    VmSession(Allocator& allocator, VmHost* host) noexcept;
    // 남은 instance를 모두 Detach한다(CloseSession — 실행 문맥 ledger가 0이 된다).
    ~VmSession() noexcept;
    VmSession(const VmSession&) = delete;
    VmSession& operator=(const VmSession&) = delete;

    // session 모듈 목록에 더한다(다른 모듈 기반 클래스를 찾는 범위). linked는 링크에 성공했고
    // session의 host로 링크했어야 하며 session보다 오래 산다. 같은 경로의 다른 모듈은 거부한다
    // (기반 찾기가 섞이지 않게). 실패: 그 밖이면 InvalidArgument,
    // 할당 실패는 OutOfMemory.
    Result<void> AddModule(const VmLinkedModule& linked) noexcept;

    // session 모듈 목록이다(더한 순 — 진단·시험).
    Span<const VmLinkedModule* const> Modules() const noexcept {
        return modules_.View();
    }

    // handle에 module의 classIndex 클래스 instance를 붙이고 기반 먼저 `$init`을 부른다. 반환은
    // instance 번호, init은 초기화 실행 결과(fault면 instance를 만들지 않고 NoBytecodeIndex를
    // 돌려준다). 실패: 모듈이 session에 없거나 클래스 번호가 범위 밖이거나 handle에 이미 instance가
    // 있거나 handle이 살아 있지 않으면 InvalidArgument, 할당 실패는 OutOfMemory.
    Result<uint32> CreateInstance(uint64 handle, const VmLinkedModule& module, uint32 classIndex,
                                  VmCallResult& init) noexcept;

    // ---- host 연동(ScriptRuntime 9절 — EI2d1) ----
    // classIndex 클래스의 초기값을 엔진 객체 없이(this = 0) 캡처한다: 기반 먼저 각 `$init`을 캡처
    // 저장소에서 돌린다(사슬 클래스의 필드 명령은 그 저장소를 쓴다). 캡처 중 host 호출(host 필드·
    // 문맥·native·리터럴·발행)은 막힌다. fault·막힌 호출·두 번 캡처한 값의 차이(비결정)는
    // NeedsInit(out은 비운다)이다. 실패: 닫혔거나 실행 중이거나 모듈이 session에 없거나 클래스
    // 번호가 범위 밖이면 InvalidArgument, 할당 실패는 OutOfMemory(out은 비운다). out의 이전 값은
    // 놓는다.
    //
    // 사용 예:
    //   VmInitialValues initial(allocator);
    //   auto captured = session.CaptureInitialValues(linked, classIndex, initial);
    //   ...
    //   session.ReleaseInitialValues(initial);
    Result<VmCaptureOutcome> CaptureInitialValues(const VmLinkedModule& module, uint32 classIndex,
                                                  VmInitialValues& out) noexcept;

    // values의 Buf를 놓고 비운다(이 session이 만든 캡처 — 실패하지 않는다).
    void ReleaseInitialValues(VmInitialValues& values) noexcept;

    // values의 초안 쓰기 write를 host의 SetField에 넘길 호출 창으로 만든다(ScriptRuntime 12절
    // EI2f9 f9-D5 — subobject 기본값 hook의 재생). 창은 그 쓰기의 bank 값(Buf는 values가 참조를
    // 쥔다 — host가 보관하면 Retain)이고 묶음 번호는 write.binding, 실행 문맥은 이 session의
    // 것이다. values가 바뀌거나 놓일 때까지 유효하다. 범위 밖 write는 거짓(call은 그대로).
    //
    // 사용 예:
    //   VmHostCall call;
    //   if (session.DraftWriteCall(values, write, call)) { host.SetField(call, subobject); }
    bool DraftWriteCall(VmInitialValues& values, uint32 write, VmHostCall& call) noexcept;

    // values의 초안 쓰기 write가 local 쓰기(Sparks 클래스 필드 — ScriptRuntime 12절 EI2f9 f9-D9,
    // 다른 모듈 클래스 필드도 — 34장 32.92절 EI6e4)면 그 필드를 선언한 클래스의 링크(같은 모듈이면
    // 초안 모듈, 다른 모듈이면 푼 주인)를 owner에, CLAS 번호(owner 안)를 classIndex에 두고 참이다.
    // local 쓰기가 아니거나 범위 밖이거나 주인을 그 뒤 다시 링크했으면 거짓.
    bool LocalDraftWriteClass(const VmInitialValues& values, uint32 write,
                              const VmLinkedModule*& owner, uint32& classIndex) const noexcept;

    // local 초안 쓰기 write를 기본값으로 둘 수 있는 모양인지다(유지 자원 필드가 아니고 bank·slot
    // 수가 필드 배치와 같다 — 등록 때 거른다, f9-D9). local 쓰기가 아니면 거짓.
    bool LocalDraftWriteFits(const VmInitialValues& values, uint32 write) const noexcept;

    // 붙은 instance의 저장소 위치 at(bank 안)에 spawn 뒤 쓰기 bit(SparksReload K5)가 있는지다(진단·
    // 시험). 범위 밖은 거짓.
    bool FieldWritten(uint32 instance, uint32 bank, uint32 at) const noexcept;

    // values의 local 초안 쓰기 write를 붙은 instance handle(Sparks component subobject)의 필드에
    // 기본값으로 둔다(f9-D9): Changed·OnFieldWritten 없음, 쓰기 bit(SparksReload K5)는 세운다(생성
    // 인자는 소유자의 override — reload의 새 기본값이 덮지 않는다), Buf는 새 값 Retain 뒤 이전 값
    // Release. 쓰기 bit는 `$init` 실행 중(initializing)이어도 세운다. 오류: handle에 붙은
    // instance가 없음 NotFound, local 쓰기가 아님·범위 밖·필드 클래스가 instance 클래스 사슬
    // 밖·유지 자원 필드· 배치 불일치 InvalidArgument, instance 메모리 예산 초과 CapacityExceeded.
    //
    // 사용 예(subobject 기본값 hook):
    //   if (auto applied = session.ApplyLocalDraftWrite(values, write, subobject); !applied) { ...
    //   }
    Result<void> ApplyLocalDraftWrite(const VmInitialValues& values, uint32 write,
                                      uint64 handle) noexcept;

    // handle에 classIndex 클래스 instance를 `$init` 없이 붙인다. initial이 있으면 그 값으로 채우고
    // (Buf는 참조를 더해 공유 — VM 값은 COW), null이면 0·null이다. 쓰기 bit·Changed는 없다. 엔진
    // instance hook(attach — 생성 중 객체) 전용이라 host의 생존 판정을 보지 않는다(host가 정체성을
    // 보증한다, ScriptRuntime 10절). 다른 호출자는 CreateInstance를 쓴다. 실패: CreateInstance와
    // 같고 (생존 판정 제외), initial이 그 클래스의 캡처가 아니면 InvalidArgument다.
    Result<uint32> AttachInstance(uint64 handle, const VmLinkedModule& module, uint32 classIndex,
                                  const VmInitialValues* initial) noexcept;

    // instance 클래스 사슬의 `$init`을 기반 먼저 돌린다(CreateInstance(init)의 초기화와 같다 — 쓰기
    // bit·Changed·OnFieldWritten 없음, 명령 수 합산). fault여도 instance는 남는다(결과로 알리고
    // Faults()에 기록한다 — spawn hook trap과 같다).
    // 실패: 닫혔거나 실행 중이거나 붙지 않은 instance면 InvalidArgument, 할당 실패는 OutOfMemory.
    Result<VmCallResult> RunInit(uint32 instance) noexcept;

    // classIndex 클래스의 CLAS 필드 field(classFields 절대 번호 — 그 클래스 범위 안)의 instance
    // 저장소 위치다(기반 구역 포함). 범위 밖·모르는 클래스면 거짓이다. pending은 아직 적용하지 않은
    // reload 쌍이다: 다른 모듈 기반은 그 새 revision에서 찾는다(적용 전에 새 revision 배치를 미리
    // 계산하는 reload 준비 — ScriptRuntime 34장 32.92절 EI6e4b 발견. 쌍의 옛 revision은 보지
    // 않는다).
    //
    // 사용 예(reload 준비):
    //   session.FieldLocation(fresh, classIndex, field, location, pairs);
    bool
    FieldLocation(const VmLinkedModule& module, uint32 classIndex, uint32 field,
                  VmFieldLocation& out,
                  Span<const VmReloadModule> pending = Span<const VmReloadModule>()) const noexcept;

    // 붙은 instance의 저장소다(없으면 빈 span). host의 쓰기는 쓰기 bit·Changed를 내지 않고(쓰기
    // bit는 MarkHostWrite로 표시한다), Buf를 바꾸면 Execution().Retain·Release로 참조를 맞춘다.
    // 다음 instance 생성·Detach까지 유효하다.
    VmInstanceStorage InstanceStorage(uint32 instance) noexcept;

    // host가 instance 저장소의 bank at부터 slots를 썼다(엔진 경로 쓰기 — 편집·override·저장
    // 복원)는 표시다: reload가 그 값을 새 기본값으로 덮지 않도록 쓰기 bit를 켠다(SparksReload K5 —
    // ScriptRuntime 29장 32.8절). `$init` 안(초기화 중)이나 없는 instance·bank는 무시한다.
    //   session.MarkHostWrite(instance, static_cast<uint32>(BytecodeBank::Scalar), at, 1);
    void MarkHostWrite(uint32 instance, uint32 bank, uint32 at, uint32 slots) noexcept {
        MarkWritten(instance, bank, at, slots);
    }

    // instance의 Buf 저장소 at 자리를 incoming으로 바꿔도 instance 메모리 예산(instanceMemory)
    // 안인지다 (host의 저장소 쓰기도 VM SETF와 같은 예산을 지킨다 — ScriptRuntime 10절). 붙지 않은
    // instance는 거짓이다.
    bool InstanceBufferFits(uint32 instance, uint32 at, const VmBuffer* incoming) const noexcept;

    // instance의 kind hook을 기반 사슬 순(기반 먼저)으로 부른다. scalars·refs는 this 뒤 인자(Tick의
    // dt 등)다. 첫 fault에서 멈추고 그 결과, 아니면 마지막 결과(hook이 없으면 Returned·0 steps)다.
    Result<VmCallResult> RunHook(uint32 instance, BytecodeHookKind kind, Span<const uint64> scalars,
                                 Span<const uint64> refs,
                                 Span<VmBuffer* const> buffers = Span<VmBuffer* const>()) noexcept;

    // host 수명 통로(World 수명 칸 — ScriptRuntime 11장 14절 EI3b1b)의 RunHook이다. 두 가지가
    // RunHook과 다르다:
    // - fault의 spawn 경로 판정이 VM의 첫 Enable 판정 대신 spawning이다(host가 판단한다 — 꺼진 채
    //   Spawn한 객체를 나중에 켜는 Enable은 재활성화로 격리). spawning fault면 그 진입의 발행을
    //   버리고, host가 Detach한다.
    // - 사슬의 hook 함수마다 선언한 Scalar 매개변수 수만큼만 scalars 앞에서 넘긴다(`on Tick()`과
    //   `on Tick(dt: float)`가 한 사슬에 섞일 수 있다).
    // 사용 예:
    //   const uint64 dt = platform::BitCast<uint64>(deltaSeconds);
    //   auto ticked = session.RunLifecycleHook(instance, BytecodeHookKind::Tick, false,
    //                                          Span<const uint64>(&dt, 1));
    // 결과·실패는 RunHook과 같다. 넘긴 scalars가 어떤 hook의 선언보다 적으면 InvalidArgument다.
    Result<VmCallResult> RunLifecycleHook(uint32 instance, BytecodeHookKind kind, bool spawning,
                                          Span<const uint64> scalars) noexcept;

    // host 물리 통로(TriggerEnter·TriggerExit·CollisionEnter·CollisionExit — ScriptRuntime 15장
    // 19.9절 f3-D3)의 RunHook이다. publisher는 상대 객체 handle(재진입 판정 key — 0이면 상대가
    // 없다)이고, refs·buffers는 this 뒤 인자다(Trigger: other·trigger, Collision: other와 Buf
    // hit — hook 함수마다 선언한 수만큼만 앞에서 넘긴다). 사슬의 hook 함수마다 재진입 정책(형식
    // 18)을 본다: 같은 (instance, 함수, publisher)의 정지 실행이 있으면 `@skipWhileBusy`는 그
    // 함수를 건너뛰고(SkippedWhileBusy에 센다) `@restart`는 그 실행을 취소한 뒤 새로 돈다.
    // 사용 예:
    //   const uint64 refs[] = {otherHandle, triggerHandle};
    //   auto entered = session.RunPhysicsHook(instance, BytecodeHookKind::TriggerEnter,
    //                                         otherHandle, Span<const uint64>(refs, 2));
    // 결과·실패는 RunHook과 같다. kind가 물리 hook이 아니면 InvalidArgument다.
    Result<VmCallResult>
    RunPhysicsHook(uint32 instance, BytecodeHookKind kind, uint64 publisher,
                   Span<const uint64> refs,
                   Span<VmBuffer* const> buffers = Span<VmBuffer* const>()) noexcept;

    // instance의 Start 실행 수다: 맨 아래 frame이 Start hook 함수인 정지 루트 실행(하위 실행
    // 제외)이다. 재개 뒤 다시 정지하면 같은 실행이고, 끝·fault·취소로 0이 된다(O(1)). host가
    // Start의 완료를 판정한다(ScriptRuntime 11장 14절 EI3b1b). 붙지 않은 instance는 0이다.
    uint32 StartExecutions(uint32 instance) const noexcept;

    // 진입을 실행 중(native 호출 안)인지다. host가 수명 통로 진입을 거른다(중첩 거부 — spawn 범위
    // 밖).
    bool Running() const noexcept {
        return execution_.running_;
    }

    // spawn 범위를 연다(Docs/Design/ScriptRuntime/25-EI4-Plan.ko.md 29.18절 b-D3). 생성 host
    // 함수(`World.Spawn` 등)가 host 호출 안에서 연다. 범위가 열려 있으면 실행 중이어도 다음을
    // 받는다: NewInstance·AttachInstance(새 instance는 이 범위 것이다), 열린 범위들의 instance에
    // 대한 RunInit·RunLifecycleHook/RunHook의 Awake·Enable(중첩 진입 — 부른 조각과 예산·호출 깊이를
    // 나누고 정지하지 않는다, 발행은 부른 조각 뒤에 전달된다)·Detach. 그 밖의 실행 중 진입은
    // 지금처럼 거부한다. 반환은 EndSpawn에 넘길 범위 번호다. 사용 예(host 생성 함수 안):
    //   auto scope = session.BeginSpawn();
    //   if (!scope) { return VmFaultKind::BudgetExceeded; }   // 깊이 상한
    //   auto made = session.AttachInstance(handle, module, classIndex, nullptr);
    //   ... RunInit · RunLifecycleHook(Awake, true) · RunLifecycleHook(Enable, true) ...
    //   static_cast<void>(session.EndSpawn(scope.Value()));
    // 오류: 실행 중이 아니면(host 호출 밖) WrongContext, VmMaxSpawnNesting 깊이를 넘으면
    // CapacityExceeded, 닫힌 session InvalidArgument.
    Result<uint64> BeginSpawn() noexcept;

    // scope(BeginSpawn의 반환)를 닫는다. 가장 안쪽 범위여야 한다(아니면 InvalidArgument). 범위에서
    // 붙인 instance는 그대로 남는다.
    Result<void> EndSpawn(uint64 scope) noexcept;

    // 가장 안쪽 spawn 범위가 지금 도는 조각의 것인지다(29.18절 b-D9). 범위를 연 뒤 스크립트에 다시
    // 들어갔으면(생성 hook 안) 그 안에서 열지 않은 범위라 거짓이다. 열린 범위가 없어도 거짓이다.
    bool InFreshSpawn() const noexcept;

    // 다른 범위(또는 실행 밖)에서 붙인 instance를 가장 안쪽 spawn 범위로 옮긴다(29.18절 b-D9).
    // 만들기와 깨우기를 나눈 생성(World::SpawnActorDeferred 뒤 FinishSpawning)의 깨우기가 부른다.
    // 아직 깨우지 않은 instance에만 쓴다. 이미 열린 범위의 것이면 할 일이 없다. 오류: 열린 범위가
    // 없거나 붙어 있지 않은 instance면 InvalidArgument.
    Result<void> JoinSpawn(uint32 instance) noexcept;

    // instance를 this로 module의 function을 부른다(refs는 this 뒤 Ref 인자).
    Result<VmCallResult> Call(uint32 instance, const VmLinkedModule& module, uint32 function,
                              Span<const uint64> scalars, Span<const uint64> refs,
                              Span<VmBuffer* const> buffers) noexcept;

    // instance를 this로 module의 동기 function을 부르고 반환 값을 결과에 담는다(ScriptRuntime 43장
    // 33.9절 — C++ 가상 함수의 Sparks 재정의 호출). 실행 중이 아니면 Call과 같은 새 진입이다(발행은
    // 반환 전에 전달된다). 실행 중(host 호출 안)이면 중첩 진입이다: 부른 조각과 명령 예산·호출
    // 깊이를 나누고, 발행은 부른 조각 뒤에 전달되며, fault는 그 중첩 실행만 끝낸다(바깥 frame은
    // 이어서 돈다). 중첩 fault가 격리를 정하면 격리는 맨 바깥 실행이 끝난 뒤 적용된다(그때까지 같은
    // instance의 CallSync는 skipped). 붙은 instance면 받는다(spawn 범위·파괴 대기·동시 실행 상한과
    // 무관). 격리된 instance는 call.skipped다.
    // 사용 예(host 함수 안):
    //   auto synced = session.CallSync(instance, linked, function, scalars, {}, {});
    //   if (synced && synced.Value().call.outcome == VmOutcome::Returned) {
    //       use(synced.Value().values[0]);
    //   }
    //   session.ReleaseSyncResult(synced.Value()); // Buf 반환이면 참조를 놓는다
    // 실패(VM을 돌리지 않는다): session이 닫혔거나 instance가 붙지 않았거나 function이 범위
    // 밖이거나 인자 모양(this 포함 bank별 slot 수)이 함수 테이블과 다르거나 async 함수(await 지점이
    // 있다)이거나 반환 slot이 VmSyncMaxReturnSlots를 넘으면 InvalidArgument, 할당 실패는
    // OutOfMemory.
    Result<VmSyncResult> CallSync(uint32 instance, const VmLinkedModule& module, uint32 function,
                                  Span<const uint64> scalars, Span<const uint64> refs,
                                  Span<VmBuffer* const> buffers) noexcept;

    // CallSync 결과의 Buf 반환 참조를 놓고 slots를 0으로 둔다(Buf가 아니면 slots만 지운다).
    void ReleaseSyncResult(VmSyncResult& result) noexcept;

    // instance 없이(this 없음) module의 최상위 function을 부른다(SparksRuntime 2.8절 — `@test`
    // 실행기). 진입 규칙(발행 전달·반환 값 보관·fault 위치 기록)은 Call과 같고, 정지하면 그 실행은
    // instance 없이 session에 남는다(동시 실행 상한·격리 계수 없음, Detach가 건드리지 않고
    // CloseSession이 취소한다). 재개·끝은 Deliveries의 재개 기록(child 거짓)으로 본다.
    // 사용 예:
    //   auto called = session.CallFunction(linked, function, {}, {}, {});
    //   while (called && called.Value().outcome == VmOutcome::Suspended && ...) {
    //       session.Advance(1.0 / 60.0, 1.0 / 60.0); // Deliveries에서 끝을 찾는다
    //   }
    // 실패: session이 닫혔거나 실행 중이거나 function이 범위 밖·메서드(이름 `Owner.Name`)이거나
    // 인자 모양(bank별 slot 수)이 함수 테이블과 다르면 InvalidArgument, 할당 실패는 OutOfMemory.
    // instructions는 이 호출의 명령 상한이다(0이면 fragmentInstructions). 이 호출이 낸 이벤트의
    // 전달과 뒤의 재개는 제 예산으로 돈다.
    Result<VmCallResult> CallFunction(const VmLinkedModule& module, uint32 function,
                                      Span<const uint64> scalars, Span<const uint64> refs,
                                      Span<VmBuffer* const> buffers,
                                      uint64 instructions = 0) noexcept;

    // 필드 버퍼와 저장소를 놓고 instance를 테이블에서 뺀다(번호는 뒤의 CreateInstance가 다시 쓸 수
    // 있다). 연결·정지 실행·조각의 쓰기 기록·확보한 Changed 자리도 지운다. 실패: 실행 중이면
    // InvalidArgument(없는 번호는 성공 — 할 일 없음).
    Result<void> Detach(uint32 instance) noexcept;

    // 붙은 instance를 모두 Detach한다(CloseSession).
    void DetachAll() noexcept;

    // 붙은 instance 수다.
    uint32 AttachedCount() const noexcept;

    // handle에 붙은 instance 번호다(없으면 NoBytecodeIndex).
    uint32 Find(uint64 handle) const noexcept;

    VmExecution& Execution() noexcept {
        return execution_;
    }

    // ---- 발행·전달(SparksRuntime 2.3절 — LC6b) ----

    // 상한(SL 5.4절 — 프로젝트 설정의 기본값).
    static constexpr uint32 MaxCascadeDepth = 16;
    static constexpr uint32 MaxDeliveriesPerPhase = 65536;
    static constexpr uint32 MaxQueuedItems = 262144;

    // 새 스크립트 단계를 연다: 단계당 전달 수를 0으로 두고 이월 항목을 전달한다.
    Result<void> OpenPhase() noexcept;

    // ---- 자기 기기에서 도는 RPC(ScriptRuntime 58장) ----

    // 수신 객체가 시작하기를 기다리는 RPC의 상한이다(루트 객체마다).
    static constexpr uint32 MaxWaitingRpcsPerRoot = 1024;

    // 시작을 기다리던 RPC를 부른 순으로 돌린다. host가 객체의 시작 처리 바로 뒤에 부른다. 기다리는
    // 것이 있으면 새 단계를 열어(OpenPhase와 같다) 준비된 것을 큐의 이월 항목보다 먼저 돌리고,
    // 없으면 아무 일도 하지 않는다. 아직 기다리는 대상이 있는 루트는 그 뒤의 호출도 남는다. 실패는
    // OpenPhase와 같다.
    Result<void> RunWaitingRpcs() noexcept;

    // 시작을 기다리는 RPC 수다.
    uint32 WaitingRpcCount() const noexcept {
        return waitingRpcCount_;
    }

    // 본문을 돌리지 않고 버린 RPC 수다(누적 — 까닭은 IgnoredSites의 VmRpcDrop). fault가 큐를 비워
    // 함께 없어진 것(연쇄 상한, 실패한 생성)은 세지 않는다. 그 fault가 알린다.
    uint64 DroppedRpcs() const noexcept {
        return droppedRpcs_;
    }

    // host 진입 발행이다(native 이벤트·시험): 발행자 handle과 key의 항목을 깊이 1로 넣고 전달한다.
    // 인자는 Scalar·Ref·Buf별(Buf는 빌려 준다 — 항목이 참조를 더한다). 실행 중(native 호출 안)이면
    // 지금 조각의 깊이 + 1로 넣기만 한다(전달은 바깥 진입). key의 글자는 항목이 전달될 때까지(이월
    // 포함) 살아 있어야 한다 — 링크한 모듈의 key나 host가 고정한 글자를 쓴다.
    Result<void> Emit(uint64 publisher, const VmEventKey& key, Span<const uint64> scalars,
                      Span<const uint64> refs, Span<VmBuffer* const> buffers) noexcept;

    // native 발행 inbox의 상한이다(ScriptRuntime 13장 d1-D5 — 엔진발 항목, 스크립트 큐 상한과
    // 따로).
    static constexpr uint32 MaxNativeInboxItems = 262144;

    // publisher(handle)를 듣는 이가 있는지다: 그 발행자의 연결(`on`)이나 끝나지 않은 이벤트
    // 대기(`await`)가 하나라도 있으면 참이다(ScriptRuntime 13장 17.7절 — host가 듣는 이 없는
    // 엔진 쪽 발행을 인자 변환·inbox 전에 거른다). O(1)이다. 색인을 다시 세다 할당이 실패한
    // 뒤(reload 되돌리기)에는 늘 참이다(거르지 않을 뿐 — 전달은 그대로 맞다).
    bool HasListeners(uint64 publisher) const noexcept {
        return !listenersExact_ || listeners_.Find(publisher) != nullptr;
    }

    // 두 Buf 값이 같은지다(SL 5.3절 Changed 비교 — 문자열 byte, 컨테이너·struct·Result는 원소별,
    // Text는 실행 문맥의 host 같음 hook, 둘 다 null이면 같다). host가 엔진 값 사본을 비교할 때
    // 쓴다(ScriptRuntime 18절 e1-D5).
    bool ValuesSame(const VmBuffer* left, const VmBuffer* right) const noexcept;

    // publisher(handle)의 Changed를 지금 낼 수 있는지다(ScriptRuntime 18절 e1-D7): VM instance면
    // 활성일 때만(쓰기의 Changed와 같은 규칙), 그 밖(엔진 객체)은 늘 참이다.
    bool ChangedPublishable(uint64 publisher) const noexcept;

    // host 필드 묶음 binding(GETF가 쓰는 VmHostBinding::id)으로 object의 값을 창에 읽는다
    // (ScriptRuntime 18절 e1-D5 — host가 Changed 값 사본을 만들고 비교할 때, GETF와 같은 host
    // 코드). 창은 그 묶음의 bank 배치다: Scalar는 scalars, Ref는 refs, Buf는 buffers(새 참조 —
    // 호출자가 Execution().Release로 놓는다). buffers는 null로 시작한다. 실행 밖에서도
    // 부른다(사용자 코드는 계산 속성 getter뿐). 실패: 닫힌 session·host 없음·host
    // fault(InvalidArgument — 원인은 host 로그), 할당 실패(OutOfMemory — 만든 버퍼는 놓았다).
    Result<void> ReadHostField(uint64 object, uint64 binding, Span<uint64> scalars,
                               Span<uint64> refs, Span<VmBuffer*> buffers) noexcept;

    // host가 묶은 엔진 Event의 native 발행이다(ScriptRuntime 13장 d1-D5 — 구독 thunk가 부른다).
    // 실행 중(조각이 부른 native 함수 안의 발행, host 조각 끝 hook 안)이면 Emit의 실행 중 길과
    // 같다(지금 조각 깊이 + 1, 같은 루트 — 전달은 바깥 진입). 실행 밖이면 inbox에 넣기만 하고 다음
    // OpenPhase가 이월 항목(새 루트·재검증)으로 전달한다 — 다른 진입은 inbox를 전달하지 않는다.
    // 인자는 Emit과 같다(Buf는 빌려 준다). 실패: 닫힌 session은 InvalidArgument,
    // 상한(inbox·연쇄)으로 버리면 CapacityExceeded(DroppedNativeEvents가 센다 — 조각 fault 아님),
    // 할당 실패. key 글자는 항목이 전달될 때까지 살아 있어야 한다(host 정규 key).
    Result<void> PostNative(uint64 publisher, const VmEventKey& key, Span<const uint64> scalars,
                            Span<const uint64> refs, Span<VmBuffer* const> buffers) noexcept;

    // 구독자 하나에게만 주는 native 발행이다(ScriptRuntime 20장 24.8절 c3-D2 — 같은 발행자를 여러
    // instance가 듣지만 각자 자기 소스에서 받는 언어 이벤트, 예: 입력 phase). PostNative와 같되
    // 항목은 subscriber(instance handle)의 연결·이벤트 대기에만 간다. 전달 때 그 instance가
    // 떼어졌거나 번호가 다시 쓰였으면 아무에게도 주지 않는다. 오류는 PostNative와 같고,
    // subscriber가 붙은 instance가 아니면 NotFound(항목 없음 — 버림 수에 세지 않는다)다.
    Result<void> PostNativeTo(uint64 subscriber, uint64 publisher, const VmEventKey& key,
                              Span<const uint64> scalars, Span<const uint64> refs,
                              Span<VmBuffer* const> buffers) noexcept;

    // 엔진 경로(host 필드 연산 prepare — Registry 경로 쓰기·편집·직렬화 적용)로 instance 필드를 곧
    // 바꿀 것을 기록한다(ScriptRuntime 18절 e2-D1). SETF 기록과 같다: 판정 구간(조각 — 실행 밖이면
    // 다음 Drain까지)에서 처음이면 지금 값을 시작 값으로 두고, 활성 instance이고 억제 문맥이 아니면
    // Changed 자리를 확보한다. 판정은 실행 중이면 그 조각 끝, 실행 밖이면 다음 Drain 시작이다(값이
    // 같으면 자리 취소, 바뀌면 그 필드를 소스로 쓰는 연결을 다시 푼다). key는 필드의 정규
    // key({모듈 경로, `클래스.필드`} — 링크의 Field 참조 key와 같은 글자)이고 글자는 Changed가
    // 전달될 때까지 살아 있어야 한다(이월될 수 있다). bank·at·slots는 instance 저장소
    // 위치다(FieldLocation). 큐·연쇄 상한이면 Changed만 버리고 DroppedNativeEvents에 센다(e2-D3).
    // 실패: 닫힌 session·붙지 않은 instance·범위 밖 위치(InvalidArgument), 할당 실패(OutOfMemory —
    // 기록 없음).
    Result<void> NoteExternalWrite(uint32 instance, const VmEventKey& key, uint32 bank, uint32 at,
                                   uint32 slots) noexcept;

    // 상한으로 버린 native 발행 수다(누적).
    uint64 DroppedNativeEvents() const noexcept {
        return droppedNativeEvents_;
    }

    // inbox에서 다음 OpenPhase를 기다리는 native 항목 수다.
    uint32 InboxCount() const noexcept {
        return static_cast<uint32>(inbox_.Size());
    }

    // publisher의 native 발행 항목이 아직 전달 전(inbox나 큐)인지다(host가 죽은 발행자의 연결
    // 정리를 그 뒤로 미룬다 — ScriptRuntime 13장 d1-D4, 리뷰 M1). 발행자별 수 테이블 조회다(O(1)).
    bool HasNativeItems(uint64 publisher) const noexcept {
        return nativePending_.Contains(publisher);
    }

    // publisher의 host 묶음 binding 이벤트 연결을 모두 지운다(각각 OnEventDisconnected — 발행자가
    // 죽어 구독이 없어진 칸의 정리, ScriptRuntime 13장 d1-D4). 끝나지 않은 그 발행자·묶음의 이벤트
    // 대기는 실패시킨다(발행자 파괴와 같다 — 기다리는 실행이 취소된다, d1b1). 실행 중이면
    // InvalidArgument다.
    Result<void> DisconnectPublisher(uint64 publisher, uint64 binding) noexcept;

    // 마지막 진입(RunHook·Call·Emit·OpenPhase)에서 실행된 handler 기록이다(다음 진입이 지운다).
    struct Delivery {
        uint64 subscriber = 0;
        const VmLinkedModule* module = nullptr;
        uint32 function = NoBytecodeIndex;
        VmCallResult result;
        bool resumed = false; // 정지했던 실행의 재개(SparksRuntime 2.4절)
        // 재개된 실행이 하위 실행(CALLW — `All`·`Race` 인자)이다(SparksRuntime 2.8절). 하위 fault로
        // 끝난 부모의 기록은 부모가 하위 실행인지를 따른다.
        bool child = false;
        // 적용 루프·프레임 끝 정리가 부른 수명 hook(SparksRuntime 2.6절 — function은 없다).
        bool hook = false;
        BytecodeHookKind hookKind = BytecodeHookKind::Enable;
        // StartLaunches가 시작한 떼어 낸 실행(ScriptRuntime 50장 dl-D2 — 결과는 첫 조각).
        bool launched = false;
    };

    Span<const Delivery> Deliveries() const noexcept {
        return deliveries_.View();
    }

    // 큐에 남은(이월) 항목 수다.
    uint32 QueuedCount() const noexcept;

    // 표준 복제 컨테이너 필드 하나가 한 조각에서 내는 원소 이벤트의 상한이다(ScriptRuntime 56장
    // 7b-D24).
    static constexpr uint32 MaxElementEvents = 4096;

    // 상한·큐·메모리 때문에 원소 이벤트를 내지 못하고 `Reset`을 낸 횟수(필드와 조각마다 한 번)에,
    // 큐·연쇄 상한으로 버린 원소 이벤트와 `Reset`의 수를 더한 것이다(누적).
    uint64 DroppedElementEvents() const noexcept {
        return droppedElementEvents_;
    }

    // 큐에 남은 항목 중 native 발행 항목 수다(MaxNativeInboxItems가 상한 — 진단·시험).
    uint32 NativeQueuedCount() const noexcept {
        return nativeQueued_;
    }

    // 전달 전 native 항목이 있는 발행자 수다(HasNativeItems 테이블 — 진단·시험: 다 전달하면 0).
    usize NativePendingPublishers() const noexcept {
        return nativePending_.Count();
    }

    // ---- async(SparksRuntime 2.4절 — LC6c) ----

    // 호스트 프레임의 경계를 연다(프레임 +1 — 호스트 프레임의 첫 스크립트 단계, ScriptWorld의
    // ScriptInput). 그 뒤 같은 프레임의 Advance는 프레임을 다시 올리지 않으므로, 재개 단계 앞에서
    // 등록한 NextTick·Delay(0 이하) 대기는 그 프레임이 아니라 다음 프레임의 재개 단계에서 풀린다(SL
    // 6.1절). 부르지 않으면 Advance가 프레임을 올린다(단독 VM). Advance 없이 두 번 부르면 프레임이
    // 두 번 오른다(부를 때마다 경계 하나 — 빠진 재개 단계는 대기를 늦출 뿐이다). 실패: 닫혔거나
    // 실행 중이면 InvalidArgument.
    Result<void> BeginFrame() noexcept;

    // 시계를 진행하고(프레임 +1 — BeginFrame이 연 프레임이면 올리지 않는다) 가변 재개 단계(새
    // 스크립트 단계 — 이월 항목 전달 포함)를 돈다:
    // 단계 시작 때 기한이 된 Delay·NextTick 대기의 실행을 (등록 프레임, instance 생성 번호, 등록
    // 순번) 순으로 재개한다. 재개된 실행은 Deliveries에 resumed로 남는다. 실패: 실행 중이거나
    // delta가 유한한 0 이상이 아니면 InvalidArgument, 할당 실패는 OutOfMemory.
    // paused면 `Clock.Game` Delay와 NextTick을 완료하지 않는다(SL 6.1절 — UI 시계 대기는 진행).
    Result<void> Advance(double gameDelta, double uiDelta, bool paused = false) noexcept;
    // 고정 재개 단계(NextFixedTick — 새 스크립트 단계)를 돈다.
    Result<void> FixedStep() noexcept;
    // 정지해 있는 실행 수다.
    uint32 SuspendedCount() const noexcept;
    // instance가 시작했거나 instance를 this로 쓰는 frame이 있는 정지 실행을 취소한다(ScriptRuntime
    // 46장 33.12절 so-D9 — 엔진이 그 객체의 대기 중 비동기를 버린다, UE AbortLatentActions). 대기를
    // 돌려받고 frame의 Buf를 놓으며, 하위 실행(All·Race 인자)이면 부모 묶음에 알린다(Race는 남은
    // 인자를 기다리고 All·단독은 부모도 끝난다). 실행 중에도 부를 수 있다: 지금 도는 조각과 그
    // 조각이 아직 기다리지 않은 하위 실행(All·Race 인자를 시작하는 중 — 대기 묶음의 맨 위를
    // 기다리는 정지 실행이 없다)은 취소하지 않는다(취소는 await 지점에서만 — SL 6.1절, 46장 so-D9).
    // 그 instance의 시작 전 떼어 낸 실행 요청(`Launch` — 50장 dl-D3)도 지운다. 결과는 줄어든 정지
    // 실행 수(번진 취소 포함)와 지운 요청 수의 합이다. 범위 밖·붙지 않은 번호는 0이다. 사용 예:
    //   const uint32 cancelled = session.CancelWaitingCalls(instance);
    uint32 CancelWaitingCalls(uint32 instance) noexcept;
    // 떼어 낸 실행 요청(`Launch` — CALLD, ScriptRuntime 50장 37.2절 dl-D2)을 넣은 순서대로
    // 시작한다. 요청 하나는 Call과 같은 새 진입이다(this는 요청의 instance — 첫 정지나 끝까지
    // 돈다). 부른 때 있던 요청만 시작한다: 시작한 조각이 다시 Launch한 요청은 남아 다음 부름이
    // 시작한다(host는 LaunchCount가 0이 될 때까지 진입 끝 순회 상한 안에서 다시 부른다 — 자기를
    // 다시 Launch하는 함수도 한 부름을 끝없이 늘리지 않는다). 시작할 때 instance가 떼어졌거나(번호
    // 재사용 포함) 파괴 대기면 요청을 버리고, 동시 실행 상한이면 Call처럼
    // 건너뛴다(SkippedExecutions에 센다 — dl-D4). 시작 전 요청은 그 instance의
    // 취소(CancelWaitingCalls, Disable·Detach·격리)와 reload·모듈 제거·닫기가 지운다(dl-D3). host는
    // 가장 바깥 진입이 끝날 때 부른다(ScriptRuntime은 EndLifecycleEntry). 결과는 시작한 실행
    // 수다(건너뛴 것·버린 것 제외). 한 부름이 한 진입 기록이다: 앞 진입의 Deliveries·로그를 지우고,
    // 시작한 요청마다 launched 기록(첫 조각의 결과)을 남기며 로그를 이어 모은다(요청이 없어도
    // 부르면 기록이 지워진다 — host는 LaunchCount를 먼저 본다). 사용 예(진입 끝):
    //   while (session.LaunchCount() != 0 && rounds++ < limit) {
    //       if (auto started = session.StartLaunches(); !started) { break; }
    //   }
    // 실패: 실행 중이거나 비우는 중(안쪽 부름)이면 WrongContext다(요청은 남는다). 인자 복사·
    // 시작의 할당 실패는 첫 오류(OutOfMemory 등)다 — 그 요청은 버리고 나머지는 시작한다.
    Result<uint32> StartLaunches() noexcept;
    // 시작 전 떼어 낸 실행 요청 수다(시험·진단).
    uint32 LaunchCount() const noexcept {
        return pendingLaunches_;
    }

    // 대기 테이블의 살아 있는 항목 수다(재개·취소된 대기는 돌려받는다 — 장시간 반복에도 일정).
    uint32 WaitCount() const noexcept;
    // ---- 지연 적용·종료(SparksRuntime 2.6절 — LC6d2) ----

    static constexpr uint32 MaxApplyRounds = 64;        // 적용 루프(SL 9.3절)
    static constexpr uint32 MaxPendingRequests = 65536; // 요청 큐 상한(넘으면 CapacityExceeded)

    // 활성 전환·파괴 요청을 넣는다(실행 중에도 — host native `SetEnabled`·`Destroy`가 부른다).
    // 실패: 없는 instance·session 종료 뒤면 InvalidArgument, 할당 실패는 OutOfMemory.
    Result<void> RequestEnabled(uint32 instance, bool enabled) noexcept;
    Result<void> RequestDestroy(uint32 instance) noexcept;
    // 스크립트 단계 끝: 요청 순으로 Enable·Disable hook을 돌리고(그 emit은 같은 큐로 전달) 그동안
    // 생긴 요청을 이어 처리한다(64회 — 남으면 다음 단계로). 파괴 요청은 PendingDestroy로 표시한다.
    Result<void> ApplyRequests() noexcept;
    // 프레임 끝 정리: PendingDestroy instance를 요청 순으로 Disable(활성이면) → Destroy hook →
    // Detach한다.
    Result<void> EndFrame() noexcept;
    // session을 닫는다(SL 9.1절): admission 차단 → 모든 instance Detach → 큐·Changed 자리 폐기 →
    // 연결·대기 테이블 해제. 뒤에는 실행 문맥 ledger가 0이다. 실행 중이면 InvalidArgument.
    Result<void> CloseSession() noexcept;
    // World가 끝날 때 session을 연 채로 엔진 객체 상태를 버린다(ScriptRuntime 16장 20.1절 g1-D2 —
    // travel): 모든 instance를 hook 없이 떼고(정지 실행 취소·유지 자원·연결 — 통지 짝 포함) 큐·
    // inbox·쓰기 기록·연결·대기·청취 색인·요청·파괴 요청·상태 변화·조각 대기·전달 기록을 버린다.
    // 모듈·revision·프레임 수·시계·fault 진단 테이블은 남기고, 다시 붙일 수 있다. session의 난수
    // stream은 다음에 쓸 때 새 seed로 시작한다(VmHost::RandomSeed). 실행 중이면 InvalidArgument.
    Result<void> ReleaseWorldState() noexcept;
    // 남은(다음 단계로 넘긴) 요청 수다.
    uint32 PendingRequests() const noexcept {
        return static_cast<uint32>(requests_.Size());
    }

    // 지금 VM 프레임 번호다(호스트 프레임마다 하나 — BeginFrame, 그것이 없으면 Advance가 올린다;
    // 재개 순서 키·대기 판정의 시계). 진단·시험용이다.
    uint64 Frame() const noexcept {
        return frame_;
    }

    // 적용 루프가 64회 안에 끝나지 않아 요청을 다음 단계로 넘긴 횟수다(보고).
    uint64 DeferredApplies() const noexcept {
        return deferredApplies_;
    }

    // ---- fault 처리·격리(SparksRuntime 2.6절 — LC6d3, SL 8.3절) ----

    // 시계를 멈춘 session으로 둔다(ScriptRuntime 55장 55.3절 — 편집 World). host가 Advance를
    // 부르지 않는 session이다. 기다림은 끝나지 않고 떼어 낸 실행은 시작하지 않으므로, 멈춘 동안
    // `await`와 `Launch`는 그 자리에서 fault ClockStopped다. 프레임이 흐르지 않아 격리 창(아래)이
    // 닫히지 않으므로 fault를 격리 횟수에 세지 않는다. fault 기록과 host 알림은 그대로다.
    // 단계를 여는 host도 없으므로 이벤트 전달 예산(MaxDeliveriesPerPhase)은 바깥 진입마다 새로
    // 센다. 이미 정지한 실행과 센 횟수는 바꾸지 않는다. 실행 중이 아닐 때 부른다.
    void SetClockStopped(bool stopped) noexcept {
        clockStopped_ = stopped;
    }

    bool ClockStopped() const noexcept {
        return clockStopped_;
    }

    static constexpr uint32 IsolationFaults = 3;         // 이 수번째 fault에서 격리
    static constexpr uint64 IsolationWindowFrames = 600; // 그 fault들이 든 프레임 폭(경계 포함)

    enum class InstanceState : uint8 {
        Normal,
        TicksStopped, // Tick 계열 fault — 그 모듈이 다시 링크될 때까지 Tick·FixedTick·LateTick 없음
        Isolated      // admission은 Destroy hook만
    };

    InstanceState StateOf(uint32 instance) const noexcept;

    // 이 instance의 함수를 더 부르지 않는지다. 격리됐거나, 도는 실행이 끝나면 격리한다.
    bool RefusesCalls(uint32 instance) const noexcept;

    // Tick 중지나 격리가 처음 선, 또는 Tick 중지가 풀린 instance 기록을 out에 옮기고 비운다
    // (ScriptRuntime 12장 15절 b2-D5·28장 32.4절 a-D7). 기록은 Tick 계열 hook fault의 Tick 중지와
    // 격리(재활성화 Enable·Start fault, 격리 창의 세 번째 fault), ApplyReload의 Tick 중지 해제마다
    // 한 번이다(지금 상태는 StateOf로 본다). 진입 경계는 기록을 비우지 않으므로 host는 바깥 진입이
    // 끝날 때 꺼낸다(꺼내지 않으면 넘친 수만 는다). CloseSession이 비운다.
    //
    // 사용 예:
    //   VmStateChanges changes;
    //   session.TakeStateChanges(changes);
    //   for (uint32 at = 0; at < changes.count; ++at) {
    //       StopTicks(host.FromVm(changes.handles[at]));
    //   }
    void TakeStateChanges(VmStateChanges& out) noexcept;

    // 꺼내지 않은 상태 변화 기록이 있는지다(바깥 진입 끝마다 부르는 빠른 길 — 기록 배열을 옮기지
    // 않는다).
    bool HasStateChanges() const noexcept {
        return stateChanges_.count != 0 || stateChanges_.overflowed != 0;
    }

    // fault 위치별 기록이다: (모듈과 그 링크 세대, 함수, 주소, 종류)마다 첫 상세(원문 위치·instance
    // handle)와 횟수(SL 8.3절 "보고" — 재링크한 새 revision은 새 위치다). CloseSession이 비운다.
    struct FaultRecord {
        const VmLinkedModule* module = nullptr;
        uint64 generation = 0;
        uint32 function = NoBytecodeIndex;
        uint32 address = NoBytecodeIndex;
        VmFaultKind kind = VmFaultKind::None;
        BytecodeLocation location;
        uint64 instance = 0; // 첫 fault의 instance handle(없으면 0)
        uint64 count = 0;
    };

    Span<const FaultRecord> Faults() const noexcept {
        return faults_.View();
    }

    // 무시한 요청의 위치별 기록이다(ScriptRuntime 42장 34.3절 ls3-D1 — fault 테이블과 같은 모양,
    // CloseSession이 비운다).
    Span<const VmIgnoredSite> IgnoredSites() const noexcept {
        return ignored_.View();
    }

    // 실행을 끝낸 `try` 실패의 위치별 기록이다(ScriptRuntime 48장 35.4절 lg-D7 — CloseSession이
    // 비운다).
    Span<const VmFailedTrySite> FailedTrySites() const noexcept {
        return failedTries_.View();
    }

    // ---- 예산(SparksRuntime 2.6절 — LC6d4) ----

    // 예산을 바꾼다(host가 session을 만들 때 — SD34 실행 중 변경 금지). 실패: 실행 중이거나 0인
    // 상한이 있으면 InvalidArgument.
    Result<void> SetBudgets(const VmSessionBudgets& budgets) noexcept;

    const VmSessionBudgets& Budgets() const noexcept {
        return budgets_;
    }

    // 연결 상한으로 거부한 연결 시도 수(소스가 바뀌어 다시 풀 때마다 다시 센다), 동시 실행 상한으로
    // 건너뛴 실행(전달·Call) 수다(보고 — 거부는 fault가 아니다).
    uint64 DroppedConnections() const noexcept {
        return droppedConnections_;
    }

    uint64 SkippedExecutions() const noexcept {
        return skippedExecutions_;
    }

    // ---- 로드 요청(SparksRuntime 2.6절 — LC6d5) ----

    // host가 로드 요청의 끝을 알린다(언제든 — 실행 중이어도): 그 요청을 기다리는 대기를 끝내고
    // 결과(VmLoadOutcome — 버퍼는 대기마다 Retain, host는 자기 참조를 그대로 쥔다)를 둔다. 재개는
    // 다음 재개 단계다(SL 5.4절 순서 5). 기다리는 대기가 없으면 할 일이 없다(host가 WatchLoad로
    // 알린다).
    //   VmLoadOutcome done;
    //   done.buffer = array; // 또는 done.value = asset, 실패면 done.error = code + 1
    //   session.CompleteLoad(request, done);
    void CompleteLoad(uint64 request, const VmLoadOutcome& outcome) noexcept;

    // ---- 값 방문(Docs/Design/ScriptRuntime/25-EI4-Plan.ko.md 29.5절 a1-D5) ----

    // session이 쥔 Ref 값 하나를 받는 함수다. VM을 부르지 않아야 한다.
    using RefVisitor = void (*)(void* context, uint64 value) noexcept;

    // session이 쥔 모든 Ref 값을 방문한다: instance 필드, 정지 실행 frame의 레지스터, 로드 대기의
    // 결과, 발행 큐·native 수신함의 인자, 보관한 반환 값(bank를 모르는 slot은 Ref로 본다 —
    // 보수적), 그리고 그 버퍼 안의 Ref(컨테이너 key·값, struct Ref 구역, Result 값 — 자식 버퍼는
    // 재귀). 같은 값이 여러 번 올 수 있고 0과 대기 handle(IsVmWaitHandle)은 건너뛴다. host가 표시
    // 회수(에셋 값의 상주 유지 — EI4-D4)에 쓴다.
    //   (void)session.VisitRefValues(&MarkAsset, &assets);
    // 실패: visit이 null이면 InvalidArgument, 실행 중(native 호출 안)이면 WrongContext(실행 조각의
    // 레지스터는 방문하지 않는다).
    Result<void> VisitRefValues(RefVisitor visit, void* context) const noexcept;

    // 캡처한 초기값(CaptureInitialValues의 out — session 밖, host가 쥔다)이 쥔 Ref 값을 방문한다
    // (Docs/Design/ScriptRuntime/25-EI4-Plan.ko.md 29.32절 c4-D6): Ref·Buf(버퍼 안 Ref 포함)와 초안
    // 쓰기 값·버퍼다. 초안 쓰기 값은 bank를 모르므로 Ref로 본다(보수적 — 값을 더 오래 살릴 뿐이다).
    // 0과 대기 handle은 VisitRefValues처럼 건너뛴다.
    //   (void)VmSession::VisitInitialRefValues(record.initial, &PinAsset, &assets);
    // 실패: visit이 null이면 InvalidArgument.
    static Result<void> VisitInitialRefValues(const VmInitialValues& values, RefVisitor visit,
                                              void* context) noexcept;

    // ---- 객체 교체(Docs/Design/ScriptRuntime/28-EI6-Plan.ko.md 32.34절 EI6c2b) ----

    // session이 쥔 객체 참조를 from에서 to로 바꾼다(클래스 재생성의 참조 교체 — UE
    // FArchiveReplaceObjectRef 대응): VisitRefValues가 방문하는 Ref 값(버퍼 안 포함 — Map·Set의
    // Ref key는 색인을 다시 만든다, 보관한 반환 값의 scalar slot은 bank를 몰라 두지만 반환 버퍼는
    // 바꾼다), 연결·이벤트 대기·큐 항목·정지 실행 재진입 key의 발행자. host가 묶은 엔진 Event
    // 연결·대기는 새 발행자 연결 통지(OnEventConnected) 뒤 옛 발행자 해제 통지를 낸다. 그다음 붙어
    // 있고 켜진 instance마다 handler 경로를 다시 푼다(지우기 전부 → 더하기 — 남은 발행자는 순번
    // 유지). 값 교체는 쓰기가 아니므로 Changed를 발행하지 않는다(c2b-D4). report는 처음부터 채운다.
    //   const VmObjectRemap remaps[] = {{oldActor, newActor}};
    //   VmRemapReport report;
    //   if (auto remapped = session.RemapObjects(remaps, report); !remapped) { ... }
    // 실패(검사 — 아무것도 바꾸지 않는다): 실행 중 WrongContext, reload 적용 중 Busy, 닫힌 session
    // ShuttingDown, 빈 목록·0·대기 handle·from = to·from 중복·to 중복·to가 from 집합
    // InvalidArgument, 바꾼 key가 같은 Map·Set의 다른 key와 같아짐 InvalidArgument, 정렬 사본 할당
    // 실패 OutOfMemory. 값 교체 뒤의 host 연결 통지·경로 다시 풀기 실패(할당 등)는 그 오류이고 바꾼
    // 것은 남는다 — 뒤집은 테이블로 다시 불러 되돌린다(c2b-D5).
    Result<void> RemapObjects(Span<const VmObjectRemap> remaps, VmRemapReport& report) noexcept;

    // 캡처한 초기값(이 session의 CaptureInitialValues 결과 — host가 쥔다)의 Ref 값을 RemapObjects와
    // 같은 테이블로 바꾸고 바꾼 수를 돌려준다(초안 쓰기 값은 쓰기의 bank가 Ref인 것만). 실패는
    // RemapObjects의 검사(실행 중·reload 중은 보지 않는다 — session 밖 저장소다)와 같고 아무것도
    // 바꾸지 않는다.
    Result<uint32> RemapInitialRefValues(VmInitialValues& values,
                                         Span<const VmObjectRemap> remaps) const noexcept;

    // ---- R3 재생성 값 보관(Docs/Design/ScriptRuntime/28-EI6-Plan.ko.md 32.40절 c4-D2) ----

    // 붙은 instance의 쓴 필드 값을 out에 담는다(out은 먼저 비운다 — 쥔 Buf는 놓는다). 클래스
    // 사슬(파생 → 기반)의 필드 중 쓰기 bit가 있는 것만이고, 유지 자원 필드는 담지 않고 held로
    // 센다(옛 instance가 끝나며 멈춘다). instance는 바뀌지 않는다.
    // 오류: 실행 중 WrongContext, reload 적용 중 Busy, 닫힌 session ShuttingDown, 붙지 않은
    // instance InvalidArgument, 할당 OutOfMemory(out은 비워진다).
    //   VmSavedValues saved(allocator);
    //   if (auto kept = session.SaveInstanceValues(old, saved); !kept) { ... }
    Result<void> SaveInstanceValues(uint32 instance, VmSavedValues& out) noexcept;

    // saved를 붙은 instance(보통 새 revision 클래스의 새 instance)에 쓴다. 새 사슬 필드마다 소스를
    // 찾는다: 같은 이름 클래스의 같은 이름 필드, 없으면 사슬 어디서든 같은 이름(기반이 바뀌어
    // 필드가 다른 클래스로 옮긴 경우), 그다음 `@formerly` 옛 이름 순이고 보관 필드 하나는 한 번만
    // 쓴다. 표기·형태·bank·slot이 같으면 옮기고, 형태만 다르면(Sparks enum·struct 배치) 변환하며,
    // 그 밖은 손실(새 기본값)이다. 쓴 칸은 쓰기 bit를 세우고 Changed를 발행하지 않는다(reload 보존
    // 규칙). 유지 자원 필드는 쓰지 않는다. report는 처음부터 채운다.
    // 오류: 실행 중 WrongContext, reload 적용 중 Busy, 닫힌 session ShuttingDown, 붙지 않은
    // instance InvalidArgument, 변환 실패는 그 오류(OutOfMemory·InvalidArgument — 앞서 쓴 칸은
    // 남는다, 호출자가 instance를 버린다).
    Result<void> RestoreInstanceValues(uint32 instance, const VmSavedValues& saved,
                                       VmRestoreReport& report) noexcept;

    // saved가 쥔 Buf 참조를 놓고 비운다.
    void ReleaseSavedValues(VmSavedValues& saved) noexcept;

    // ---- hot reload(Docs/Design/SparksReload.ko.md — LC7) ----

    static constexpr uint32 MaxRevisions = 8; // 모듈별 살아 있는 revision(SL 12.4절)

    // session 모듈 old를 fresh(같은 모듈 경로의 새 revision — 새 VmLinkedModule이고 session의
    // host로 링크·import 풀기에 성공했다)로 바꾸는 계획을 세운다(클래스·필드·handler·함수 대응 —
    // SparksReload 5절). session은 바뀌지 않는다. 판정 실패(fresh가 아직 참조되는 이전 revision
    // 객체)와 잘못된 인자는 reason에 이유(영어 한 문장)를 쓰고 InvalidArgument다. instance가 있는
    // 클래스의 삭제·기반 변경(R3 필요 — 제자리로 적용할 수 없음)은 reason을 쓰고 Unsupported다
    // (ScriptRuntime 32.130절 c3-D9). 할당 실패는 OutOfMemory다.
    // 사용 예:
    //   VmReloadPlan plan(allocator);
    //   if (session.PlanReload(old, fresh, VmReloadExecutions::Cancel, plan, reason)) {
    //       auto report = session.ApplyReload(plan);
    //   }
    Result<void> PlanReload(const VmLinkedModule& old, const VmLinkedModule& fresh,
                            VmReloadExecutions executions, VmReloadPlan& plan,
                            StringBuilderBase& reason) noexcept;
    // 모듈 묶음 판(SparksReload 6절 LC7c2b): 모든 쌍을 한 계획으로(적용도 한 번 — all-or-nothing).
    // 위 판정에 더해 old·fresh 중복, fresh가 묶음의 옛 revision을 import함, 묶음 밖 session 모듈이
    // 묶음의 옛 revision을 import함(그 모듈도 묶음에 넣는다)이 판정 실패다. removing은 같은
    // 요청에서 뺄 session 모듈이다(모듈 목록 변경 — CheckModuleRemoval로 검사했고 적용 뒤
    // RemoveModules로 뺀다): 그 모듈의 옛 revision import는 판정 실패가 아니다(빠진 뒤 이전
    // revision 기록이 옛 revision을 쥔다). leaving은 host가 적용 전에 뗄 instance다(R3 재생성 —
    // ScriptRuntime 30장 32.40절 c4-D3): 삭제·기반 변경 판정이 그들을 보지 않는다. 적용 때 아직
    // 붙어 있으면 ApplyReload가 InvalidArgument다(session 그대로). 붙지 않은 번호는
    // InvalidArgument다.
    Result<void> PlanReload(Span<const VmReloadModule> modules, VmReloadExecutions executions,
                            VmReloadPlan& plan, StringBuilderBase& reason,
                            Span<const VmLinkedModule* const> removing = {},
                            Span<const uint32> leaving = {}) noexcept;

    // 계획을 적용한다(실행 중이 아닌 reload 경계 — SparksReload K3·5절): 새 클래스 기본값 레코드와
    // instance마다 새 저장소(옮긴 값 — 쓴 필드만, 유지 자원은 그대로 — 과 새 기본값) 준비 → 저장소·
    // session 모듈·연결 교체 → 활성 instance 연결 다시 풀기(남는 발행자는 순서 유지, 새 `on`은 끝)
    // → 확정: 옮기지 않은 유지 자원 필드 멈춤, Tick 중지 해제, 실행 취소(정책·삭제 handler·옮기지
    // 못한 필드 참조), 큐 항목 교체, 취소된 Start 다시 부르기(적용 기록 `hook` 전달). OutOfMemory면
    // session은 그대로다(연결 다시 풀기의 실패도 되돌린다 — Start 다시 부르기의 할당 실패만 보고의
    // restartError). 새 `$init`이 fault면(기본값 레코드 재합성 실패), 계획 뒤 instance가 생겼거나
    // 다른 reload로 old가 바뀌었거나 실행 중이면 InvalidArgument(session 그대로). 옛 revision은
    // References가 false가 될 때까지 host가 보관한다(Keep 실행·큐 항목이 쓴다). gate가 있으면 확정
    // 앞에서 부르고, 오류를 돌려주면 되돌린 뒤 그 오류다(VmReloadGate — session 그대로).
    Result<VmReloadReport> ApplyReload(VmReloadPlan& plan, VmReloadGate gate = {}) noexcept;

    // session이 linked를 아직 참조하는지다(지금 모듈, instance, 연결, 큐 항목, 정지 실행의 frame,
    // 이전 revision 코드의 필드 번역 경로). false면 host가 그 revision 객체와 bytecode를 놓아도
    // 된다. 부를 때 더는 필요 없는 이전 revision 기록을 정리한다(놓기 전에 반드시 묻는다).
    bool References(const VmLinkedModule& linked) noexcept;

    // 모듈 목록에 넣지 않고 돌린 code를 host가 놓는다: 그 fault·무시한 요청 기록과 디버거의 정지
    // 자리 표를 버린다. References(code)가 false일 때, 실행 중이 아닐 때 부른다.
    void ForgetCode(const VmLinkedModule& code) noexcept;

    // ---- 모듈 목록 변경(Docs/Design/SparksReload.ko.md 6절 LC7d — ScriptRuntime 29장 32.26절)
    // ----

    // 모듈 제거 검사다(session을 바꾸지 않는다). removing은 뺄 session 모듈, bundle은 같은 요청의
    // reload 쌍이다(비어도 된다 — 새 revision이 removing을 부르면 안 된다). 거부(InvalidArgument,
    // reason에 영어 한 문장): session 닫힘·실행 중, removing이 session 모듈이 아니거나 겹침,
    // removing 밖 session 모듈(bundle의 옛 revision은 빼고)이나 bundle 새 revision이 removing을
    // import하거나 그 클래스를 `<경로>:Class` 기반으로 씀. removing 클래스의 붙은 instance(기반
    // 사슬 포함)는 Unsupported다(다시 만들어야 해 제자리로 적용할 수 없음 — ScriptRuntime 32.130절
    // c3-D9). reason 쓰기의 할당 실패는 그 오류다.
    //   if (session.CheckModuleRemoval(removing, pairs, reason) &&
    //       session.ReserveModuleRemoval(removing.Size())) {
    //       // ... PlanReload(pairs, executions, plan, reason, removing)·ApplyReload(plan) ...
    //       session.RemoveModules(removing);
    //   }
    Result<void> CheckModuleRemoval(Span<const VmLinkedModule* const> removing,
                                    Span<const VmReloadModule> bundle,
                                    StringBuilderBase& reason) const noexcept;
    // RemoveModules가 쓸 이전 revision 기록 자리를 잡는다(할당 실패는 OutOfMemory — 바꾸지 않는다).
    Result<void> ReserveModuleRemoval(usize count) noexcept;
    // 검사한 모듈을 session 목록에서 빼고 후속 없는 이전 revision 기록에 넣는다. 실패하지 않는다
    // (CheckModuleRemoval·ReserveModuleRemoval 뒤 session을 바꾸는 다른 호출 없이 부른다 — reload
    // 쌍의 ApplyReload는 된다). Keep 실행이 import로 닿는 동안 References가 참이고, 끝나면 거짓이다
    // (host가 놓는다). 목록에 없는 모듈은 Fatal이다(계약 위반).
    void RemoveModules(Span<const VmLinkedModule* const> removing) noexcept;
    // 방금 AddModule한 linked를 목록에서 뺀다(모듈 목록 변경의 되돌리기 — 이전 revision 기록에 넣지
    // 않는다). session이 목록 밖에서 참조하면(instance·연결·큐·정지 실행) Fatal이다. 목록에 없으면
    // 할 일이 없다.
    void DropModule(const VmLinkedModule& linked) noexcept;

    // ---- Gate G4 주입(SparksRuntime 4절 — 시험 전용) ----

    // nth번째로 실행되는 `AWAIT`(1부터)에서 fault를 내거나(cancel이 false) 정지 직후 그 실행을
    // 취소한다(cancel). 0이면 주입하지 않는다. AwaitCount는 지금까지 실행된 `AWAIT` 수다.
    void InjectAwait(uint32 nth, bool cancel) noexcept {
        injectAt_ = nth;
        injectCancel_ = cancel;
    }

    uint32 AwaitCount() const noexcept {
        return awaitCount_;
    }

    // Gate G5(SparksReload 6절 — 시험 전용): 다음 ApplyReload가 연결 다시 풀기까지 마친 뒤 되돌리기
    // 경로를 밟고 InvalidArgument를 돌려준다(그 적용이 앞에서 실패하면 주입은 일어나지 않는다).
    void InjectReloadRollback() noexcept {
        injectRollback_ = true;
    }

    // 주입이 실제로 일어났는지다(fault를 냈거나 취소를 실행했다 — 헛도는 G4를 잡는다).
    bool InjectionFired() const noexcept {
        return injectionFired_;
    }

    // Gate G5 대조 상태(시험 전용 — SparksReload 6절, LC7c 리뷰 4)를 out 끝에 붙인다: session 모듈
    // 목록, 연결마다 (발행자, 구독자, 모듈, handler, key 글자 위치·길이, 순번), 다음 연결 순번,
    // instance마다 쓰기 bit와 Tick 중지 모듈. 할당 실패면 false.
    bool AppendGateState(Array<uint64>& out) const noexcept;

    // 연결 테이블 항목 수다(G1 — Detach 뒤 0).
    uint32 ConnectionCount() const noexcept {
        return static_cast<uint32>(connections_.Size());
    }

    // `@skipWhileBusy`로 버린 이벤트 수다(디버거 표시 — SL 6.1절 SD11).
    uint64 SkippedWhileBusy() const noexcept {
        return skippedWhileBusy_;
    }

    // trace 관찰을 둔다(ScriptRuntime 16장 20.6절 g3-D1). VM은 trace를 직접 쓰지 않고 이 함수들을
    // 부른다(null 함수는 그 관찰을 끈다 — 포인터 검사 하나). 실행 중에 바꾸면 다음 실행 조각부터
    // 쓴다. 조각 끝은 그 시작을 알린 sink에만 낸다(쌍이 깨지지 않는다).
    //
    //   VmTraceSink sink;
    //   sink.context = &recorder;
    //   sink.segmentBegin = &Recorder::Began;   // 조각마다(새 실행·재개)
    //   session.SetTraceSink(sink);
    //   ...
    //   session.SetTraceSink(VmTraceSink{});    // 끈다
    void SetTraceSink(const VmTraceSink& sink) noexcept {
        trace_ = sink;
    }

    const VmTraceSink& TraceSink() const noexcept {
        return trace_;
    }

    // instance의 필드 저장소(기반 사슬 전체 — bank별)다(시험·덤프용).
    struct FieldView {
        Span<const uint64> scalars;
        Span<const uint64> refs;
        Span<VmBuffer* const> buffers;
    };

    FieldView Fields(uint32 instance) const noexcept;
    // instance의 클래스 사슬(파생 → 기반, 다른 모듈 기반 포함 — 엔진 기반은 빠진다)을 modules·
    // classes에 담고 그 수를 돌려준다(두 span 중 짧은 길이까지 — 시험·덤프용).
    uint32 ClassChain(uint32 instance, Span<const VmLinkedModule*> modules,
                      Span<uint32> classes) const noexcept;
    // instance의 클래스다.
    const VmLinkedModule* ModuleOf(uint32 instance) const noexcept;
    uint32 ClassOf(uint32 instance) const noexcept;
    // 클래스 구역의 bank별 시작(기반 사슬의 slot 합)이다. 기반을 찾지 못하면 false. pending은
    // FieldLocation과 같다.
    bool
    RegionStart(const VmLinkedModule& module, uint32 classIndex, uint32 (&start)[BytecodeBankCount],
                Span<const VmReloadModule> pending = Span<const VmReloadModule>()) const noexcept;

private:
    friend class VmDebugger;
    friend class VmExecution;
    friend class VmHostCall; // 관찰 문맥(Viewer)
    friend class detail::VmLibrary;

    // 이벤트 대기 handle을 만든다(WAITEV — 실패는 0과 error). binding이 0이 아니면 host가 묶은
    // 엔진 Event라 연결과 같은 host 통지(OnEventConnected)를 낸다 — 해제 통지는 대기가 끝나거나
    // 취소되거나 돌려받힐 때 한 번이다(ScriptRuntime 13장 d1b1).
    uint64 NewEventWait(uint64 publisher, const VmEventKey& key, uint64 binding,
                        ErrorCode& error) noexcept;
    // 끝난 하위 대기 handle이다(CALLW 경계 frame이 반환·ENDEXEC로 끝남).
    uint64 NewChildDone(ErrorCode& error) noexcept;
    // 로드 요청 대기 handle이다(AWAIT의 대기 값이 마커 없는 요청 handle일 때 — 요청이 아니면 0).
    // owned면 대기가 요청을 쥐고 돌려받을 때 멈춘다(지역에 담지 않은 `try await X.Load()`), take면
    // 결과를 꺼내는 기다림이다(요청당 1회 — 두 번째는 0).
    uint64 NewLoadWait(uint64 request, bool owned, bool take, ErrorCode& error) noexcept;
    // 재개할 수 없는 정지 실행을 fault로 끝낸다(결과를 둘 수 없음 — 예산·모양): 기록·격리 창·부모
    // 전파는 보통 fault와 같다.
    Result<void> FaultSuspended(uint32 suspended, VmFaultKind kind) noexcept;
    // root 묶음에 로드 대기가 있는지다(고정 재개 단계는 재개하지 않는다 — SL 5.4절 순서 5).
    bool TreeHasLoad(uint32 root) const noexcept;
    // CALLW 경계(frame boundary)부터 맨 위까지를 하위 정지 실행으로 옮기고 하위 대기 handle을
    // child에 둔다(AWAIT가 부른다 — 부르는 쪽 frame은 실행 문맥에 남는다).
    VmFaultKind SuspendChild(usize boundary, uint64 wait, uint32 resultRegister, uint32 resultBank,
                             uint32 resultSlots, uint64& child, ErrorCode& error) noexcept;

    // 정지한 실행이다(R9 — frame stack 전체).
    struct Suspended {
        explicit Suspended(Allocator& allocator) noexcept
            : frames(allocator), generations(allocator), held(allocator), scalars(allocator),
              refs(allocator), buffers(allocator) {
        }

        Array<VmExecution::Frame> frames;
        Array<uint64> generations; // frame 모듈의 링크 세대(다시 링크했으면 재개하지 않고 취소)
        Array<uint32> held;        // frame마다 held 구간(first << 16 | count — 정지 때 보관)
        Array<uint64> scalars;
        Array<uint64> refs;
        Array<VmBuffer*> buffers;
        uint32 resultRegister = 0;
        uint32 resultBank = 0;
        uint32 resultSlots = 0;
        uint64 wait = 0;
        uint32 instance = NoBytecodeIndex;
        uint64 serial = 0; // instance 생성 번호(재개 순서 key — 번호 재사용에 안정)
        uint64 order = 0;
        uint64 childWait = 0;   // 하위 실행이면 부모 묶음 안의 하위 대기 handle
        uint32 depthOffset = 0; // 바깥 frame 수(재개 때 누적 호출 깊이 — LC6c2 리뷰 B1)
        uint64 debugId = 0;     // 디버거가 매긴 실행 번호(0이면 아직 — SparksDebugger 4.3절)
        // 이벤트 handler로 시작된 실행이면 그 발행자·handler(재진입 판정 — SD11).
        uint64 publisher = 0;
        const VmLinkedModule* handlerModule = nullptr;
        uint32 handler = NoBytecodeIndex;
        // 물리 hook으로 시작된 실행이면 그 hook 함수(재진입 판정 key는 publisher와 함께 — 형식 18).
        const VmLinkedModule* hookModule = nullptr;
        uint32 hookFunction = NoBytecodeIndex;
        bool live = false;
        bool start = false; // Start 실행(맨 아래 frame이 Start hook 함수인 루트 실행)
    };

    enum class WaitKind : uint8 {
        Delay,
        NextTick,
        NextFixedTick,
        All,
        Race,
        Event, // 발행자의 이벤트(SparksRuntime 2.5절)
        Child, // 하위 실행(CALLW)의 끝
        Load   // 로드 요청(publisher = 요청 handle — SparksRuntime 2.6절)
    };

    // 대기 하나다(handle = VmWaitTag | 세대(30비트) << 32 | 번호 — 돌려받은 번호의 옛 handle은
    // 무효). All·Race의 자식은 firstChild·nextSibling 목록이다(인자 순).
    struct Wait {
        WaitKind kind = WaitKind::NextTick;
        uint8 clock = 0; // 0 Game, 1 UI
        double deadline = 0.0;
        uint64 frame = 0;     // 등록 프레임
        uint64 fixedStep = 0; // 등록 고정 step
        uint32 firstChild = NoBytecodeIndex;
        uint32 nextSibling = NoBytecodeIndex;
        uint32 parent = NoBytecodeIndex;
        uint32 suspension = NoBytecodeIndex; // 이 대기를 기다리는 정지 실행
        uint32 instance = NoBytecodeIndex;
        uint64 order = 0;
        uint32 generation = 0;
        // Event: 발행자·key·연결 순번(전달 순서)·등록 때 큐 항목 일련번호(그 뒤 항목만 받는다).
        uint64 publisher = 0;
        VmEventKey key;
        uint64 connectionOrder = 0;
        uint64 afterSequence = 0;
        uint64 binding = 0;     // Event: host가 묶은 엔진 Event의 묶음 id(0이면 Sparks 이벤트)
        uint64 subscriber = 0;  // Event: 연결 통지의 구독자 handle(만든 조각의 instance — c3-D1)
        bool noticed = false;   // Event: host 연결 통지를 냈고 해제 통지 전이다
        bool listening = false; // Event: 발행자 청취 수(listeners_)에 들어 있다
        uint32 child =
            NoBytecodeIndex;  // Child: 하위 정지 실행 번호(끝났거나 아직 정지 전이면 없음)
        uint64 loadValue = 0; // Load: 결과 객체 handle(Ref 결과)
        VmBuffer* loadBuffer = nullptr;             // Load: 결과 버퍼(Buf 결과 — 참조 하나를 쥔다)
        uint64 loadScalar = 0;                      // Load: Scalar 결과의 bit
        uint64 loadError = 0;                       // Load: 0 성공, 아니면 `Error` case + 1
        VmLoadValue loadKind = VmLoadValue::Object; // Load: 성공 값의 모양
        bool ownsRequest = false;                   // Load: 돌려받을 때 요청을 멈춘다(ReleaseHeld)
        bool used = false;
        bool done = false;
        bool cancelled = false;
        bool awaited = false; // AWAIT가 한 번 기다렸다(다시 기다릴 수 없다)
    };

    // 로드 결과를 대기에 둔다(버퍼는 Retain — 이전 버퍼는 놓는다).
    void StoreLoadOutcome(Wait& wait, const VmLoadOutcome& outcome) noexcept;
    // 모든 로드 대기의 결과 버퍼를 놓는다(대기 테이블을 비우기 전).
    void ReleaseLoadBuffers() noexcept;

    // AWAIT(실행 중)이 부른다: 실행 문맥의 frame·레지스터를 옮겨 정지 실행을 만든다.
    VmFaultKind Suspend(uint64 wait, uint32 resultRegister, uint32 resultBank, uint32 resultSlots,
                        uint32& suspension, ErrorCode& error) noexcept;
    // 대기를 만든다(언어 함수 — 실패는 0과 error).
    uint64 NewWait(WaitKind kind, uint8 clock, double seconds, Span<const uint64> children,
                   ErrorCode& error) noexcept;
    // 단계 시작 때 완료된 대기의 정지 실행을 순서대로 재개한다.
    Result<void> ResumeDone(bool fixedPhase = false) noexcept;
    // 정지 실행 하나를 재개한다(handle은 기다리던 대기 — 바뀌었으면 하지 않는다). depth·root는 재개
    // 조각의 연쇄 깊이·루트, inDrain이면 전달 순회 안(조각 끝만 정리하고 큐는 바깥이 비운다).
    Result<void> ResumeSuspended(uint32 suspended, uint64 wait, uint32 depth, uint64 root,
                                 bool inDrain) noexcept;
    // 하위 실행의 끝(반환·fault)을 부모 묶음에 반영한다.
    Result<void> FinishChild(uint64 childWait, const VmCallResult& result, uint32 depth,
                             uint64 root, bool inDrain) noexcept;
    // 대기가 완료되지 않은 채 끝났다(발행자 파괴·하위 실행 취소 — SD13): Race는 남은 인자를,
    // All·단독은 실행을 취소한다.
    void FailWait(uint32 wait) noexcept;
    // 발행자의 Sparks 이벤트 대기를 끝낸다(Detach·격리 — 엔진 Event 대기는 host 수리가 끝낸다).
    void EndEventWaits(uint64 publisher) noexcept;
    // 대기 done 전파(All·Race)와 Race의 나머지 취소(반복 — 깊이 제한 없음).
    void CompleteWait(uint32 wait) noexcept;
    // handle을 번호로 푼다(마커·범위·세대가 맞지 않으면 false).
    bool DecodeWait(uint64 handle, uint32& index) const noexcept;
    // 엔진 Event 대기의 host 해제 통지(한 번 — noticed 마커). 끝남·취소·돌려받음이 부른다.
    void EndWaitNotice(Wait& wait) noexcept;
    // 대기와 그 하위 묶음을 돌려받는다 / 취소 표시한다.
    void FreeWaitTree(uint32 root) noexcept;
    void CancelWaitTree(uint32 root) noexcept;
    uint32 WaitRoot(uint32 index) const noexcept;
    // 실행 하나(Call·Continue)가 끝난 뒤: 이 조각이 만든 대기 중 정지 실행이 기다리지 않는 것을
    // 돌려받는다(기다리지 않은 대기 — 언어는 바로 기다린다, 손상·fault 대비).
    void SettleWaits(const Result<VmCallResult>& called) noexcept;
    // instance의 정지 실행을 취소한다(Disable·Detach — SL 6.1절). frames면 그 instance를 this로
    // 쓰는 frame이 있는 실행도 취소한다(Detach — 다른 instance의 async 메서드 안에서 정지한 실행).
    void CancelExecutions(uint32 instance, bool frames) noexcept;
    // 정지 실행 하나를 취소한다(대기를 돌려받고 frame의 Buf를 놓는다). propagate면 하위 실행의
    // 취소를 부모 묶음에 알린다(FailWait — 묶음을 돌려받는 길에서는 끈다).
    void CancelSuspended(uint32 suspended, bool propagate = true) noexcept;
    // 같은 발행자로 시작된 handler 실행이 정지해 있으면 그 번호(없으면 NoBytecodeIndex).
    uint32 FindBusy(uint32 instance, const VmLinkedModule* module, uint32 handler,
                    uint64 publisher) const noexcept;
    // 같은 publisher로 시작된 물리 hook 함수 실행이 정지해 있으면 그 번호(없으면 NoBytecodeIndex).
    uint32 FindBusyHook(uint32 instance, const VmLinkedModule* module, uint32 function,
                        uint64 publisher) const noexcept;
    void ReleaseSuspended(Suspended& suspended) noexcept;

    // 연결 하나(SL 5.5절 — 연결 테이블의 항목)다.
    struct Connection {
        uint64 publisher = 0;
        VmEventKey key;
        uint32 subscriber = NoBytecodeIndex; // instance 번호
        const VmLinkedModule* module = nullptr;
        uint32 handler = NoBytecodeIndex; // 그 모듈 handlers 번호
        bool fromArray = false;           // 배열 소스: 첫 인자가 발행한 원소
        bool active = true;
        uint64 order = 0; // 추가 순번(전달 순서)
        // host가 묶은 엔진 Event면 연결 당시 묶음 id(해제 통지에 쓴다 — 0이면 Sparks 이벤트).
        // host Changed 소스(감시 엔진 필드 — 18절 e1-D3)도 같다.
        uint64 binding = 0;
        bool changed = false; // 필드를 듣는 연결(`on X.F.Changed`·원소 이벤트)
        // 필드 연결이 듣는 원소 이벤트다(None이면 필드 전체의 Changed — ScriptRuntime 56장 7b-D21).
        BytecodeElementEvent element = BytecodeElementEvent::None;
        // 활성이 된 때의 itemSequence_다(만들 때와 다시 켤 때 새로 매긴다 — 7b-D33). 원소 이벤트는
        // 자기보다 먼저 활성이 된 연결에만 간다.
        uint64 activeSince = 0;
        // 발행자가 이벤트를 내지 않는 문맥에서 이 필드를 썼다. 발행자가 활성이면 조각 끝에 Reset을
        // 한 번 낸다(7b-D35). 원소 이벤트와 Reset 연결만 쓴다.
        bool missed = false;
        // 구독 instance의 handle이다(host 통지 — 미룬 해제 때 번호가 다시 쓰였을 수 있다, c3-D1).
        uint64 subscriberHandle = 0;
    };

    // host 연결 통지 하나다(reload의 미룬 제거·이번 reload의 더하기 — d1-D3).
    struct EventNotice {
        uint64 publisher = 0;
        uint64 subscriber = 0;
        uint64 binding = 0;
    };

    // 발행 큐 항목이다(인자는 values_·buffers_ 저장소의 구간).
    struct Item {
        uint64 publisher = 0;
        VmEventKey key;
        const VmLinkedModule* module = nullptr; // key 글자의 주인(host가 준 key면 null)
        uint32 eventRef = NoBytecodeIndex;
        uint32 depth = 1;
        uint64 root = 0;
        uint32 firstScalar = 0;
        uint32 scalarCount = 0;
        uint32 firstRef = 0;
        uint32 refCount = 0;
        uint32 firstBuffer = 0;
        uint32 bufferCount = 0;
        bool carried = false;
        // 경로 소스가 바뀐 `on A.B.Changed` handler 하나에만 전달하는 항목(SL 5.3절 — 다시 연결한
        // 뒤 한 번 전달). target은 instance 번호, serial은 그 instance의 생성 번호(번호 재사용
        // 구별).
        uint32 target = NoBytecodeIndex;
        uint64 targetSerial = 0;
        uint64 sequence = 0; // 넣은 순 일련번호(이벤트 대기는 등록 뒤 항목만 받는다)
        const VmLinkedModule* targetModule = nullptr;
        uint32 targetHandler = NoBytecodeIndex;
        bool native = false; // host 엔진 Event 발행(스크립트 큐 상한에 세지 않는다 — d1-D5)
        // 구독자 하나에게만 주는 native 항목(PostNativeTo — c3-D2)이면 그 instance 번호와 생성
        // 번호다(NoBytecodeIndex면 모든 구독자).
        uint32 only = NoBytecodeIndex;
        uint64 onlySerial = 0;
        // 원소 이벤트의 종류다. Reset이면 Reset handler에만 간다. None인 Changed 항목도 reset이
        // 참이면 Reset handler에 함께 간다(ScriptRuntime 56장 7b-D32).
        BytecodeElementEvent element = BytecodeElementEvent::None;
        bool reset = false;
        // 지움·더함·바뀜 항목은 activeSince가 이 값보다 작은 연결에만 가고, onlyConnection이 0이
        // 아니면 순번이 그 값인 연결에만 간다(7b-D33).
        uint64 elementSince = 0;
        uint64 onlyConnection = 0;
        // RPC 호출이다(ScriptRuntime 58장). publisher는 수신 객체, module과
        // callFunction·callAddress는 부른 위치, targetModule과 rpcEntry는 부를 때 찾은 RPC
        // 항목이다. key는 비었다.
        bool rpc = false;
        uint32 rpcEntry = NoBytecodeIndex;
        uint32 callFunction = NoBytecodeIndex;
        uint32 callAddress = 0;
        uint64 waitingRoot = 0; // 기다리는 동안 순서를 함께 지키는 객체(waitingRpcs_만)
    };

    // RPC 테이블의 항목 하나다.
    struct RpcEntry {
        const VmLinkedModule* module = nullptr;
        uint32 index = NoBytecodeIndex;
    };

    // `CALLRPC`의 자리다.
    struct RpcCallSite {
        const VmLinkedModule* module = nullptr;
        uint32 ref = NoBytecodeIndex;
        uint32 function = NoBytecodeIndex;
        uint32 address = 0; // 함수 첫 단어부터
    };

    // 조각 안에서 처음 쓴 필드(Changed — SL 5.3절)다. 엔진 경로 쓰기도 같다(18절 e2-D1).
    struct Write {
        uint32 instance = NoBytecodeIndex;
        VmEventKey key;                         // 필드 정규 key(소스 다시 연결 대조 — e2-D2)
        const VmLinkedModule* module = nullptr; // key 글자의 주인(host가 준 key면 null)
        uint32 bank = 0;
        uint32 at = 0; // instance 저장소 위치
        uint32 slots = 0;
        uint32 firstValue = 0; // writeValues_ 구간(Scalar·Ref) 또는 writeBuffers_ 번호(Buf)
        // 첫 쓰기에서 확보한 Changed 자리(SL 5.3절 — 활성 instance, 억제 문맥 밖).
        bool reserved = false;
        usize item = 0;
        bool changed = false;  // 조각 끝 판정: 시작 값과 다르다(소스 연결 다시 풀기)
        bool elements = false; // 표준 복제 컨테이너 필드다(원소 ID로 견준다 — 56장 7b-D14)
    };

    // 조각 도중에 켜진 원소 이벤트 연결이 켜질 때 본 값이다(ScriptRuntime 56장 7b-D33). 조각 끝에
    // 끝 값과 견주어 그 연결에만 낸다.
    struct Baseline {
        uint32 instance = NoBytecodeIndex; // 필드의 주인
        uint32 at = 0;                     // 그 instance의 Buf 저장소 위치
        uint64 connection = 0;             // Connection::order
        VmBuffer* value = nullptr;         // 참조 하나를 가진다
    };

    // PostNative·PostNativeTo의 공용 길이다(only는 구독자 하나 instance 번호, 없으면
    // NoBytecodeIndex).
    Result<void> PostNativeItem(uint32 only, uint64 publisher, const VmEventKey& key,
                                Span<const uint64> scalars, Span<const uint64> refs,
                                Span<VmBuffer* const> buffers) noexcept;
    // EMIT(실행 중)이 부른다: 항목을 넣는다. 반환은 fault 종류.
    VmFaultKind EnqueueFromScript(const VmLinkedModule& module, uint32 eventRef,
                                  Span<const uint64> scalars, Span<const uint64> refs,
                                  Span<VmBuffer* const> buffers, ErrorCode& error) noexcept;
    VmFaultKind Enqueue(uint64 publisher, const VmEventKey& key, const VmLinkedModule* module,
                        uint32 eventRef, uint32 depth, uint64 root, Span<const uint64> scalars,
                        Span<const uint64> refs, Span<VmBuffer* const> buffers, ErrorCode& error,
                        bool native = false) noexcept;
    // 연결 하나가 없어졌음을 host에 알린다(host 이벤트만 — reload 중이면 확정까지 미룬다). 발행자
    // 청취 수도 내린다.
    void NoteConnectionRemoved(const Connection& connection) noexcept;
    // 발행자 청취 수(연결 + 이벤트 대기)를 올린다(할당 실패면 false) / 내린다 / 연결
    // 테이블·대기에서 다시 센다(reload 되돌리기 — 할당 실패면 색인을 버리고 HasListeners가 늘 참).
    bool AddListener(uint64 publisher) noexcept;
    void DropListener(uint64 publisher) noexcept;
    void RecountListeners() noexcept;
    // 발행자의 전달 전 native 항목 수를 하나 올린다(할당 실패면 false — 발행을 버린다) / 내린다.
    bool AddNativePending(uint64 publisher) noexcept;
    void DropNativePending(uint64 publisher) noexcept;
    // 큐 항목을 전달하지 않고 버린다(버퍼를 놓고 native 수를 내린다 — 연쇄 상한·spawn 실패).
    void DiscardQueued(Item& item) noexcept;
    // 단계를 연다(OpenPhase·RunWaitingRpcs의 앞부분): 진입 기록, 전달 수 0, inbox 옮김, 이월 표시.
    Result<void> BeginPhase() noexcept;
    // ---- RPC(VmSessionRpc.cpp — ScriptRuntime 58장) ----
    // instance의 클래스 사슬을 아래에서 위로 보며 메서드 이름의 RPC 항목·함수를 찾는다.
    bool FindRpc(uint32 instance, StringView method, RpcEntry& out) const noexcept;
    bool FindMethod(uint32 instance, StringView method, const VmLinkedModule*& module,
                    uint32& function) const noexcept;
    // `CALLRPC`다: 여기서 돌 것이면 큐에 넣고 아니면 버린다. refs의 처음은 수신 객체다.
    VmFaultKind SendRpc(const RpcCallSite& site, Span<const uint64> scalars,
                        Span<const uint64> refs, Span<VmBuffer* const> buffers,
                        ErrorCode& error) noexcept;
    bool RpcReceiverGone(uint64 receiver) const noexcept;
    // 큐에서 꺼낸 RPC를 돌리거나 대기 목록에 넣는다(버퍼 참조는 부른 쪽이 놓는다).
    Result<void> TakeQueuedRpc(const Item& item) noexcept;
    Result<void> HoldRpc(const Item& item, uint64 root) noexcept;
    // 본문을 돌린다. 인자는 values·held에서 항목의 구간이다.
    Result<void> RunRpc(const Item& item, const Array<uint64>& values,
                        const Array<VmBuffer*>& held) noexcept;
    Result<void> NoteValidation(const Item& item, uint32 instance,
                                const Result<VmCallResult>& checked) noexcept;
    // 기다리는 항목을 루트의 수에서 빼고 끝난 것으로 표시한다(publisher 0 — 자리는
    // CompactWaitingRpcs가 없앤다). 버퍼 참조는 따로 놓는다.
    void TakeWaitingRpc(Item& item) noexcept;
    void ReleaseWaitingBuffers(const Item& item) noexcept;
    // 연쇄 상한을 넘은 발행 루트의 것을 버린다.
    void DiscardWaitingRpcs(uint64 root) noexcept;
    void ClearWaitingRpcs() noexcept;
    void CompactWaitingRpcs() noexcept;
    // 루트마다의 수를 다시 센다(handle remap — 자리는 ReserveWaitingRoots가 미리 잡는다).
    Result<void> ReserveWaitingRoots() noexcept;
    void RecountWaitingRoots() noexcept;
    // 버린 호출을 위치마다 기록한다. NoteRpcSite는 버린 수에 세지 않는다.
    void NoteRpcDrop(const Item& item, VmRpcDrop reason) noexcept;
    void NoteRpcSite(const Item& item, VmRpcDrop reason) noexcept;
    // inbox를 큐로 옮긴다(OpenPhase — 이월 항목). 실패는 할당 실패(남은 inbox는 버리고 센다).
    Result<void> MoveInbox() noexcept;
    // inbox 항목의 버퍼를 놓고 비운다.
    void ClearInbox() noexcept;
    // 로컬 필드 쓰기를 기록한다(조각에서 처음이면 시작 값 보관과 Changed 자리 확보). 반환은 쓰기
    // 명령의 fault(Changed 자리의 BudgetExceeded·CascadeLimit), 할당 실패는 error.
    VmFaultKind NoteWrite(uint32 instance, const VmLinkedModule& module, uint32 fieldRef,
                          uint32 bank, uint32 at, uint32 slots, ErrorCode& error) noexcept;
    // NoteWrite·NoteExternalWrite의 공통 기록이다. 반환은 Changed 자리의 상한 fault(자리는 없고
    // 시작 값은 기록했다), 할당 실패는 error(기록 없음).
    VmFaultKind RecordWrite(uint32 instance, const VmLinkedModule* module, const VmEventKey& key,
                            uint32 bank, uint32 at, uint32 slots, ErrorCode& error) noexcept;
    // instance의 자리 at에 이 조각의 시작 값이 이미 있어 RecordWrite가 새로 남기지 않는지다.
    bool HasStartValue(uint32 instance, uint32 bank, uint32 at) const noexcept;
    // 조각 끝: Changed 자리 확정·취소, 소스 필드가 바뀐 연결 다시 풀기. 실패는 할당자 오류.
    Result<void> EndFragment() noexcept;
    // instance의 쓰기 기록을 지운다(시작 값을 놓고 확보한 Changed 자리를 취소 — Detach).
    void DropWrites(uint32 instance) noexcept;
    // 중첩 Enable이 끝났다: 활성이 되기 전의 쓰기 기록(Changed 자리가 없는 것)만 지운다. 바로 뒤의
    // Connect가 지금 값으로 경로를 풀므로 조각 끝에서 다시 풀 것이 없다.
    void DropUnpublishedWrites(uint32 instance) noexcept;
    // handler가 필드를 듣는지다(Changed나 원소 이벤트 — 마지막 경로 마디가 그 필드).
    static bool WatchesField(const BytecodeModule& module, const BytecodeHandler& handler) noexcept;
    // instance의 Buf 저장소 at이 표준 복제 컨테이너 필드인지다.
    bool IsNetContainer(uint32 instance, uint32 at) const noexcept;
    // 방금 켜진 instance의 원소 이벤트 연결에 활성 순번을 새로 매기고, 이 조각에서 이미 쓴 필드면
    // 지금 값을 baselines_에 둔다. 실패는 할당자 오류다.
    Result<void> StartElementListening(uint32 instance) noexcept;
    // 이벤트를 내지 않는 문맥이 instance의 표준 복제 컨테이너 필드 key를 썼다고 듣는 연결에
    // 적는다(7b-D35).
    void NoteMissedElements(uint32 instance, const VmEventKey& key) noexcept;
    // 적어 둔 연결 가운데 발행자가 활성인 것에 Reset을 낸다. 실패는 할당자 오류다.
    Result<void> SendMissedResets() noexcept;
    // handler 하나에만 가는 항목을 넣는다(경로 소스가 바뀐 Changed·Reset, 놓친 Reset). 상한에 걸려
    // 넣지 못하면 버린다: 조각이 끝난 뒤라 fault를 낼 명령이 없다. 실패는 할당자 오류다.
    Result<void> QueueForHandler(uint32 instance, const VmLinkedModule& module, uint32 handler,
                                 const VmEventKey& key) noexcept;
    // Reset handler가 목록을 다시 읽기 직전이다: 이미 큐에 있는 그 필드의 원소 이벤트는 이 구독자가
    // 받지 않는다(7b-D33).
    void RestartElementListening(uint32 instance, const VmLinkedModule& module,
                                 uint32 handler) noexcept;
    // instance의 필드에서 뜬 baselines_를 놓는다(NoBytecodeIndex면 전부).
    void DropBaselines(uint32 instance) noexcept;
    // 조각 끝: 표준 복제 컨테이너 필드 하나의 원소 이벤트를 큐에 넣는다(지움 → 더함 → 바뀜). 듣는
    // 연결이 없으면 견주지 않는다. 다 넣지 못하면 하나도 넣지 않고 거짓이다(부르는 쪽이 Reset을
    // 낸다 — 7b-D24).
    bool QueueElementEvents(const Write& write, const VmBuffer* start, const VmBuffer* end,
                            bool same) noexcept;
    // 원소 이벤트 하나를 넣는다. source의 element번째 원소의 key와 값(NetArray는 값, NetSet은
    // key)이 인자다.
    bool PushElementEvent(const Write& write, BytecodeElementEvent event, const VmBuffer* source,
                          uint32 element, uint64 since, uint64 onlyConnection) noexcept;
    // 항목이 연결로 가는지다(발행자·key는 부르는 쪽이 봤다).
    static bool Receives(const Connection& connection, const Item& item) noexcept;
    // reload가 원소의 배치를 바꿀 수 있다: 남은 원소 이벤트를 필드마다 Reset 하나로 바꾼다(7b-D30).
    void ResetQueuedElementEvents() noexcept;
    // 큐의 index번째 항목이 이 조각의 쓰기가 확보한 Changed 자리다.
    bool IsChangedSlot(usize index) const noexcept;
    // instance의 field key를 경로 첫 마디로 쓰는 handler 연결을 다시 풀고, `on A.B.Changed`면 한 번
    // 전달할 항목을 넣는다(SL 5.3·5.5절).
    // phases는 ConnectRemove·ConnectAdd 조합이다(조각 끝은 바뀐 모든 필드를 지우기 전부 → 더하기
    // 전부로 — 쓰기 순서가 상한 판정을 바꾸지 않게, LC6d4 리뷰 B2).
    Result<void> Reconnect(uint32 instance, const VmEventKey& field, uint8 phases) noexcept;
    static constexpr uint8 ConnectRemove = 1;
    static constexpr uint8 ConnectAdd = 2;
    // 큐를 비운다(단계 전달 상한까지).
    Result<void> Drain() noexcept;
    // instance의 연결을 (다시) 푼다 — handler 하나(handler가 NoIndex면 전부).
    Result<void> Connect(uint32 instance, const VmLinkedModule* module, uint32 handler,
                         uint8 phases = ConnectRemove | ConnectAdd) noexcept;
    // 경로를 풀어 발행자 handle들을 publishers에 둔다(배열이면 fromArray).
    Result<void> ResolvePath(uint32 instance, const VmLinkedModule& module, uint32 firstPath,
                             uint32 pathCount, Array<uint64>& publishers, bool& fromArray) noexcept;
    // 구독자가 instance이거나 발행자가 그 handle인 항목을 지운다. 발행자 쪽 host 이벤트 연결(다른
    // 구독자의 — C++ Event는 엔진 객체의 것이다)은 남긴다: 격리면 C++가 계속 발행하고, 파괴면
    // 발행자 정리(Clear)의 release가 host 수리로 그 연결을 지운다 — 이월 native 항목을 먼저
    // 전달한 뒤(ScriptRuntime 13장 d1-D3·리뷰 M1).
    void Disconnect(uint32 instance) noexcept;
    void ReleaseItem(Item& item) noexcept;

    // 떼어 낸 실행 요청이다(dl-D2). 인자는 launchValues_(Scalar 뒤 this를 뺀 Ref)와
    // launchBuffers_(참조를 쥔다)에 있다. 시작하거나 버리면 live가 거짓이다.
    struct Launch {
        const VmLinkedModule* module = nullptr;
        uint32 function = NoBytecodeIndex;
        uint32 instance = NoBytecodeIndex;
        uint64 serial = 0;
        uint32 firstValue = 0;
        uint32 scalarCount = 0;
        uint32 refCount = 0;
        uint32 firstBuffer = 0;
        uint32 bufferCount = 0;
        bool live = false;
    };

    // CALLD가 요청을 넣는다(Buf 인자는 참조를 더 쥔다). 상한이면 BudgetExceeded, 할당 실패는
    // error(OutOfMemory)다.
    VmFaultKind QueueLaunch(const VmLinkedModule& module, uint32 function, uint32 instance,
                            Span<const uint64> scalars, Span<const uint64> refs,
                            Span<VmBuffer* const> buffers, ErrorCode& error) noexcept;
    // instance의 시작 전 요청을 버린다(NoBytecodeIndex면 모두). 결과는 버린 수다.
    uint32 DropLaunches(uint32 instance) noexcept;
    // link 모듈의 함수를 시작할 요청을 버린다(reload·모듈 제거).
    void DropModuleLaunches(const VmLinkedModule* link) noexcept;
    // 남은 요청과 그 값·버퍼를 배열 앞으로 당긴다(StartLaunches 끝 — 할당 없음).
    void CompactLaunches() noexcept;
    // 요청의 Buf 참조를 놓고 live를 내린다.
    void ReleaseLaunch(Launch& launch) noexcept;
    // 진입 하나(RunHook·Call·Emit·OpenPhase)의 앞뒤: 기록 모음·전달.
    void BeginEntry() noexcept;
    // Call·CallFunction의 공통 진입이다(인자 모양은 호출자가 본다 — refs는 this 포함).
    // instructions가 0이면 명령 상한은 fragmentInstructions다.
    Result<VmCallResult> Enter(uint32 instance, const VmLinkedModule& module, uint32 function,
                               Span<const uint64> scalars, Span<const uint64> refs,
                               Span<VmBuffer* const> buffers, uint64 instructions = 0) noexcept;

    // 지금 실행의 Random stream이다: 실행을 시작한 instance의 것이고, 없으면(최상위 함수) session의
    // 것이다. 다른 객체의 함수를 불러도 시작한 instance의 stream을 쓴다. 다음 instance 생성까지
    // 유효하다.
    RandomStream& CurrentRandom() noexcept;

    struct Instance {
        explicit Instance(Allocator& allocator) noexcept
            : scalars(allocator), refs(allocator), buffers(allocator), written(allocator) {
        }

        uint64 handle = 0;
        const VmLinkedModule* module = nullptr;
        uint32 classIndex = NoBytecodeIndex;
        bool attached = false;
        bool enabled = false;        // Enable hook이 끝났고 Disable 전(연결이 살아 있다)
        uint64 serial = 0;           // 생성 번호(session 안에서 유일 — 번호 재사용 구별)
        bool pendingDestroy = false; // 파괴 적용됨(새 전달·admission 없음 — 프레임 끝에 정리)
        // fault 처리(LC6d3).
        bool isolated = false;
        bool ticksStopped = false;
        const VmLinkedModule* tickStopModule = nullptr; // Tick fault가 난 모듈
        uint64 tickStopGeneration = 0;                  // 그 모듈의 링크 세대(새로 링크되면 푼다)
        bool destroyRan = false;   // Destroy hook을 돌렸다(격리 instance는 1회만)
        uint32 suspendedCount = 0; // 이 instance의 정지 실행 수(동시 실행 상한 — O(1))
        uint32 startCount = 0;     // 그중 Start 실행 수(StartExecutions — O(1))
        bool enabledOnce = false;  // 첫 Enable(spawn)이 끝났다 — 뒤 Enable은 재활성화
        uint64 spawnScope = 0;     // 붙인 spawn 범위 번호(범위 밖에서 붙였으면 0 — 29.18절 b-D3)
        uint64 faultFrames[IsolationFaults] = {};
        uint32 faultCount = 0;
        // 이 instance가 시작한 모든 실행이 이어 쓰는 Random stream이다(SL 6.3절). 처음 쓸 때 host의
        // seed로 시작한다(randomSeeded).
        RandomStream random{0};
        bool randomSeeded = false;
        // 실행 중 fault가 정한 격리다(맨 바깥 실행이 끝나면 적용 — 33.9절 e10c-D6).
        bool isolatePending = false;
        Array<uint64> scalars;
        Array<uint64> refs;
        Array<VmBuffer*> buffers;
        // slot별 "spawn 뒤 쓰기 있음" bit(Scalar·Refs·Buf 순으로 이은 번호 — SparksReload K5).
        Array<uint64> written;
    };

    // instance의 클래스 사슬(파생 → 기반)을 모은다. 반환은 사슬 길이(MaxBaseDepth 이하).
    static constexpr uint32 MaxBaseDepth = 64;
    uint32 Chain(uint32 instance, const VmLinkedModule* (&modules)[MaxBaseDepth],
                 uint32 (&classes)[MaxBaseDepth]) const noexcept;
    // 기반 클래스(같은 모듈, 또는 `<경로>:Class` — session 모듈, pending 쌍이 있으면 그 새
    // revision이 옛 revision을 대신한다)를 찾는다. 엔진 기반·없음은 false.
    bool BaseOf(const VmLinkedModule& module, uint32 classIndex, const VmLinkedModule*& baseModule,
                uint32& baseClass,
                Span<const VmReloadModule> pending = Span<const VmReloadModule>()) const noexcept;
    // GETF·SETF의 로컬 필드 자리다(instance가 아니면 false).
    // instance·at은 instance 번호와 저장소 위치(Changed 기록)다.
    bool FieldSlots(uint64 handle, const VmLinkedModule& module, uint32 classIndex, uint32 bank,
                    uint32 offset, uint32 slots, uint64*& values, VmBuffer**& buffers,
                    uint32& instance, uint32& at) noexcept;
    void ReleaseFields(Instance& instance) noexcept;
    // instance의 유지 자원 필드를 선언 역순(파생 → 기반)으로 멈추고 null로 둔다(Disable 뒤·Detach —
    // SparksRuntime 2.6절).
    void ReleaseHeldFields(uint32 instance) noexcept;
    // 하위 대기 childWait를 기다리는 실행의 디버거 번호다(기다리는 실행이 없으면 0).
    uint64 WaitingDebugId(uint64 childWait) noexcept;

    Allocator* allocator_;
    VmHost* host_;
    VmExecution execution_;
    Array<const VmLinkedModule*> modules_;
    // 디버거가 매긴 마지막 실행 번호다(디버거를 바꿔 붙여도 겹치지 않는다).
    uint64 debugExecutions_ = 0;
    Array<Instance> instances_;
    HashMap<uint64, uint32> byHandle_;
    // 발행·전달(LC6b).
    Array<Connection> connections_;
    // 발행자별 청취 수(연결 + 끝나지 않은 이벤트 대기 — HasListeners)와 그 색인이 정확한지다.
    HashMap<uint64, uint32> listeners_;
    bool listenersExact_ = true;
    Array<Item> queue_;
    usize queueHead_ = 0;
    // 떼어 낸 실행 요청(dl-D2)과 그 인자, StartLaunches의 인자 scratch다.
    Array<Launch> launches_;
    Array<uint64> launchValues_;
    Array<VmBuffer*> launchBuffers_;
    Array<uint64> launchScalars_;
    Array<uint64> launchRefs_;
    Array<VmBuffer*> launchArguments_;
    uint32 pendingLaunches_ = 0;
    bool launching_ = false;
    Array<uint64> itemValues_;
    Array<VmBuffer*> itemBuffers_;
    // 수신 객체의 시작을 기다리는 RPC다(58장 rp-D5 — 부른 순). 큐가 비면 큐의 인자 저장소를
    // 비우므로 자기 저장소를 갖는다. publisher가 0이면 끝난 자리다.
    Array<Item> waitingRpcs_;
    uint32 waitingRpcCount_ = 0;  // 끝난 자리를 뺀 수
    bool runningWaiting_ = false; // RunWaitingRpcs가 목록을 도는 중(자리를 옮기지 않는다)
    Array<uint64> waitingValues_;
    Array<VmBuffer*> waitingBuffers_;
    HashMap<uint64, uint32> waitingRoots_; // 루트 객체마다 기다리는 수
    HashMap<uint64, uint8> blockedRoots_;  // RunWaitingRpcs 한 번에서 막힌 루트
    uint64 droppedRpcs_ = 0;
    Array<Write> writes_;
    Array<uint64> writeValues_;
    Array<VmBuffer*> writeBuffers_;
    Array<Baseline> baselines_;
    Array<Delivery> deliveries_;
    uint64 nextOrder_ = 1;
    uint64 nextRoot_ = 1;
    uint32 currentDepth_ = 0; // 실행 중인 조각의 깊이(0은 단계를 시작한 조각)
    uint64 currentRoot_ = 0;
    uint32 deliveredInPhase_ = 0;
    bool suppressChanged_ = false; // 초기화·Awake·Enable·Disable·Destroy 문맥(host 필드의 판정)
    // Disable·Destroy 문맥이다: 누구의 Sparks 필드든 Changed를 내지 않는다(SL 5.3절). 초기화·Awake·
    // Enable은 그 instance가 아직 활성이 아니어서 자기 필드만 내지 않는다 — 다른 instance의 필드는
    // 낸다.
    bool suppressWrites_ = false;
    // host 조각 끝 hook(OnFragmentEnded) 안이다 — PostNative가 실행 중 길을 탄다(18절 e1b).
    bool fragmentHook_ = false;
    // async(LC6c).
    Array<Suspended> suspended_;
    Array<Wait> waits_;
    Array<uint32> freeWaits_;     // 돌려받은 대기 번호
    Array<uint64> fragmentWaits_; // 실행 중인 조각이 만든 대기 handle
    Array<uint32> resumeOrder_;   // 재개 단계의 순서(임시)
    Array<uint64> resumeWaits_;   // resumeOrder_ 항목이 기다리던 대기(재개 전 대조)
    uint64 currentChildWait_ = 0; // 재개 중인 하위 실행의 하위 대기(다시 정지하면 잇는다)
    // 실행 중인 조각이 Start 실행(Start hook 호출·그 재개)이다(정지하면 Suspended::start — O(1)).
    bool currentStart_ = false;
    uint64 itemSequence_ = 0; // 큐 항목 일련번호(이벤트 대기 대조)
    double gameTime_ = 0.0;
    double uiTime_ = 0.0;
    uint64 frame_ = 0;
    // BeginFrame이 이번 프레임을 열었는지다(그 프레임의 Advance는 frame_을 올리지 않는다).
    bool frameBegun_ = false;
    uint64 fixedStep_ = 0;
    uint64 nextWaitOrder_ = 1;
    uint32 currentInstance_ = NoBytecodeIndex; // 실행 중인 조각의 instance(정지 실행의 주인)
    // instance 없는 실행의 Random stream이다(CurrentRandom). World 상태를 놓으면 새 seed로 다시
    // 시작한다.
    RandomStream random_{0};
    bool randomSeeded_ = false;
    // 디버거의 식을 계산하는 중이다(VmDebugger::Evaluate). 식이 native를 거쳐 다른 instance의
    // 스크립트로 들어가도 Random은 probeRandom_에서 뽑고, fault는 어느 instance에도 적지 않는다.
    bool probing_ = false;
    RandomStream probeRandom_{0};
    uint32 pendingInstances_ = 0; // VM 마커로 파괴 대기인 붙은 instance 수(HiddenPending 빠른 길)
    // 실행 중인 handler 조각의 발행자·handler(정지 실행에 남긴다).
    uint64 currentPublisher_ = 0;
    const VmLinkedModule* currentHandlerModule_ = nullptr;
    uint32 currentHandler_ = NoBytecodeIndex;
    // 실행 중인 물리 hook 조각의 hook 함수(정지 실행에 남긴다 — 발행자는 currentPublisher_).
    const VmLinkedModule* currentHookModule_ = nullptr;
    uint32 currentHookFunction_ = NoBytecodeIndex;
    uint64 skippedWhileBusy_ = 0;
    uint64 nextSerial_ = 1;
    // 열린 spawn 범위 번호(바깥부터)와 깊이, 다음 번호다(29.18절 b-D3).
    uint64 spawnScopes_[VmMaxSpawnNesting] = {};
    // 범위를 열 때의 중첩 진입 깊이다(InFreshSpawn — b-D9).
    uint32 spawnEntryDepths_[VmMaxSpawnNesting] = {};
    uint32 spawnDepth_ = 0;
    uint64 nextSpawnScope_ = 1;
    // Gate G4 주입.
    uint32 injectAt_ = 0;
    bool injectCancel_ = false;
    uint32 awaitCount_ = 0;
    bool cancelNext_ = false;                     // 다음 정지를 취소 표시한다
    uint32 injectedSuspension_ = NoBytecodeIndex; // 조각 끝에 취소할 정지 실행
    uint64 injectedWait_ = 0;                     // 그 실행이 기다리던 대기(슬롯 재사용 대조)
    bool injectionFired_ = false;
    bool injectRollback_ = false; // G5: 다음 ApplyReload를 되돌린다
    // AWAIT 하나를 센다: 주입 fault면 true(취소 주입은 다음 정지를 표시한다).
    bool CountAwait() noexcept;
    // 지연 적용(LC6d2).
    enum class RequestKind : uint8 {
        Enable,
        Disable,
        Destroy
    };

    struct Request {
        uint32 instance = NoBytecodeIndex;
        uint64 serial = 0;
        RequestKind kind = RequestKind::Enable;
    };

    Array<Request> requests_;
    Array<Request> applying_;
    Array<Request> destroys_;
    bool closed_ = false;
    uint64 deferredApplies_ = 0;
    // 예산(LC6d4).
    VmSessionBudgets budgets_;
    uint64 droppedConnections_ = 0;
    uint64 droppedElementEvents_ = 0;
    // 활성 발행자의 missed인 연결이 있을 수 있다(조각 끝이 살핀다).
    bool missedElements_ = false;
    uint64 skippedExecutions_ = 0;
    // native 발행(d1-D5).
    Array<Item> inbox_;
    // 발행자별 전달 전 native 항목 수(inbox + 큐 — HasNativeItems). 0이 되면 지운다.
    HashMap<uint64, uint32> nativePending_;
    Array<uint64> inboxValues_;
    Array<VmBuffer*> inboxBuffers_;
    uint64 droppedNativeEvents_ = 0;
    uint32 nativeQueued_ = 0; // 큐에 든 native 항목 수(스크립트 큐 상한에서 뺀다)
    // reload 동안의 host 연결 통지(d1-D3): 제거는 확정 때, 되돌리기는 이번 더하기를 해제.
    bool deferEventRemovals_ = false;
    Array<EventNotice> deferredRemovals_;
    Array<EventNotice> reloadAdds_;
    // 조각 하나의 예산이다(Teardown이면 작은 명령 예산).
    VmLimits FragmentLimits(bool teardown) const noexcept;
    // instance의 정지 실행이 동시 실행 상한에 닿았는지다.
    bool ExecutionsFull(uint32 instance) const noexcept;
    // Buf 필드 at에 incoming을 두면 instance 메모리 예산 안인지다.
    bool FitsInstanceMemory(uint32 instance, uint32 at, const VmBuffer* incoming) const noexcept;
    // 같은 판정을 논리 크기 incomingBytes로 한다.
    bool FitsInstanceMemory(uint32 instance, uint32 at, uint64 incomingBytes) const noexcept;
    // fault 처리(LC6d3).
    Array<FaultRecord> faults_;
    Array<VmIgnoredSite> ignored_;
    Array<VmFailedTrySite> failedTries_;
    // 시계가 멈췄다(SetClockStopped).
    bool clockStopped_ = false;
    uint64 activeFrame_ = 0; // 일시 정지가 아닌 프레임 수(격리 창의 기준)
    // fault를 위치별로 기록하고, counts면 instance의 격리 창에 센다(세 번째면 격리 — 실행 중이면
    // 격리를 표시만 하고 맨 바깥 실행이 끝난 뒤 SettlePendingIsolations가 한다, e10c-D6).
    void NoteFault(uint32 instance, const VmCallResult& result, bool counts) noexcept;
    // 실행 중 정한 격리를 적용한다(맨 바깥 실행이 끝나면 VmExecution이 부른다).
    void SettlePendingIsolations() noexcept;
    uint32 pendingIsolations_ = 0; // isolatePending이 켜진 instance 수
    void RecordFault(const VmFault& fault, uint32 instance) noexcept;
    // 무시한 요청 위치를 기록한다(같은 위치는 수만 — 처음이면 host OnIgnored, ls3-D1). instance는
    // 지금 실행 조각의 것이다.
    void RecordIgnored(const VmIgnoredSite& site) noexcept;
    // `try` 실패가 실행을 끝낸 위치를 기록한다(같은 위치는 수만 — 처음이면 host OnTryFailed,
    // lg-D7). 디버거의 식 평가 중에는 기록하지 않는다. instance는 지금 실행 조각의 것이다.
    void RecordFailedTry(const VmFailedTrySite& site) noexcept;
    // trace 관찰(g3-D1): 실행 조각의 시작·끝(VmExecution이 부른다)과 건너뜀이다.
    void TraceSegmentBegin(const VmLinkedModule& module, uint32 function) noexcept;
    void TraceSegmentEnd(const Result<VmCallResult>& result) noexcept;
    void TraceSkip(uint32 instance, VmTraceSkip reason, const VmLinkedModule* module,
                   uint32 function) noexcept;
    VmTraceSink trace_;
    // 시작을 알린 조각의 sink다(끝을 그 sink에 낸다 — 사이에 바뀌어도 쌍을 지킨다).
    VmTraceSink openTrace_;
    bool traceOpen_ = false;
    // 격리(SL 8.3절): Disable hook 없이 실행 취소 → 유지 자원 필드 → 연결·이벤트 대기 폐기. 값
    // 필드는 둔다.
    void Isolate(uint32 instance) noexcept;
    // Tick 중지·격리가 처음 선 instance를 기록한다(넘치면 수만).
    void NoteStateChange(uint32 instance) noexcept;
    VmStateChanges stateChanges_;
    bool nested_ = false; // 적용 루프 안(진입 기록을 이어 모은다)
    // 수명 hook 하나를 적용 기록으로 돌린다(onlyModule이 있으면 사슬에서 그 hook 함수 하나만 —
    // reload의 Start 다시 부르기).
    Result<void> ApplyHook(uint32 instance, BytecodeHookKind kind,
                           const VmLinkedModule* onlyModule = nullptr,
                           uint32 onlyFunction = NoBytecodeIndex) noexcept;
    // spawn 경로 판정의 출처다(Infer는 VM의 첫 Enable 판정 — RunHook·적용 루프, 나머지는 host가
    // 넘긴 판정 — RunLifecycleHook이고 hook마다 Scalar 인자를 선언 수로 맞춘다).
    enum class HookSpawn : uint8 {
        Infer,
        Spawning,
        Live
    };
    // physics면 hook 함수마다 재진입 정책을 publisher key로 본다(RunPhysicsHook).
    Result<VmCallResult> RunHookImpl(uint32 instance, BytecodeHookKind kind,
                                     Span<const uint64> scalars, Span<const uint64> refs,
                                     Span<VmBuffer* const> buffers,
                                     const VmLinkedModule* onlyModule, uint32 onlyFunction,
                                     HookSpawn spawn = HookSpawn::Infer, bool physics = false,
                                     uint64 publisher = 0) noexcept;
    // 정지 실행 항목이 살아날 때·놓일 때 instance의 정지·Start 실행 수를 맞춘다(Start 여부는
    // 항목의 start — 살리는 쪽이 정한다).
    void CountSuspended(Suspended& entry) noexcept;
    void UncountSuspended(Suspended& entry) noexcept;
    // hot reload(LC7). 이전 revision(link)의 필드 번역 테이블이다: successor는 다음 revision.
    struct Retired {
        explicit Retired(Allocator& allocator) noexcept : classMap(allocator), fieldMap(allocator) {
        }

        const VmLinkedModule* link = nullptr;
        const VmLinkedModule* successor = nullptr;
        Array<uint32> classMap;
        Array<uint32> fieldMap;
        bool needed = false; // PruneRetired 임시
    };

    Array<Retired> retired_;
    // module 클래스(기반 사슬 포함)의 instance가 있는지다. leaving(instance 번호 bit 테이블 —
    // null이면 없음)의 instance는 보지 않는다(R3 재생성 — PlanReload leaving).
    bool HasInstancesOf(const VmLinkedModule& module, uint32 classIndex,
                        const Array<uint64>* leaving = nullptr) const noexcept;
    // 이전 revision 필드(module·classIndex·bank·offset)를 다음 revision 위치로 한 단계 옮긴다.
    bool TranslateField(const VmLinkedModule*& module, uint32& classIndex, uint32 bank,
                        uint32 slots, uint32& offset) const noexcept;
    // 대응 테이블 하나(module → successor)로 한 단계 옮긴다(옮기는 필드만 — 손실·삭제는 false).
    bool TranslateStep(const VmLinkedModule* successor, Span<const uint32> classMap,
                       Span<const uint32> fieldMap, const VmLinkedModule*& module,
                       uint32& classIndex, uint32 bank, uint32 slots,
                       uint32& offset) const noexcept;
    // link의 function이 필드 명령으로 참조하는 로컬 필드가 모두 계획의 새 revision까지 옮겨지는지다
    // (이전 revision 기록과 계획의 old → fresh 대응 — SparksReload 5절).
    bool FieldsReach(const VmLinkedModule& link, uint32 function,
                     const VmReloadPlan& plan) const noexcept;
    // 쌍 하나의 대응 테이블을 만든다(entry.old·fresh가 정해져 있다 — 판정 실패는 reason과
    // InvalidArgument).
    Result<void> PlanModule(VmReloadPlan::Entry& entry, StringBuilderBase& reason,
                            const Array<uint64>& leaving) noexcept;
    // link의 function이 같은 모듈 호출이나 import 호출로 flags(links[i]의 함수는 starts[i]부터)에
    // 마커가 붙은 함수를 부르는지다(LC7c 리뷰 2).
    bool CallsFlagged(const VmLinkedModule& link, uint32 function,
                      Span<const VmLinkedModule* const> links, Span<const uint32> starts,
                      Span<const uint8> flags) const noexcept;
    // 정지 실행이 frame 모듈이나 그 import 폐포로 link에 닿는지다(import는 정적으로 묶인다 — LC7c
    // 리뷰 1). 따라간 모듈이 MaxReachModules를 넘으면 닿는다고 본다.
    static constexpr uint32 MaxReachModules = 256;
    bool ExecutionReaches(const Suspended& execution, const VmLinkedModule* link) const noexcept;
    // 엔진 객체 없이 `$init`을 돌리는 임시 저장소다(그 동안만 module이 있다). SingleClass는 reload
    // 기본값 계산(SparksReload 5절 — 그 클래스 구역, 위치는 필드 offset 그대로), Chain은 초기값
    // 캡처(ScriptRuntime 9절 — 기반 사슬 전체, 위치는 RegionStart + offset)다.
    enum class StagingMode : uint8 {
        SingleClass,
        Chain
    };

    struct Staging {
        const VmLinkedModule* module = nullptr;
        uint32 classIndex = NoBytecodeIndex;
        StagingMode mode = StagingMode::SingleClass;
        uint64* scalars = nullptr;
        uint64* refs = nullptr;
        VmBuffer** buffers = nullptr;
        uint32 sizes[BytecodeBankCount] = {};
    };

    Staging staging_;
    // (module, classIndex)의 필드 명령이 임시 저장소를 쓰는지다(host 생존 검사 없음). Chain이면
    // 임시 저장소 클래스의 기반 사슬에 있는 클래스도 쓴다.
    bool IsStaging(const VmLinkedModule& module, uint32 classIndex) const noexcept;
    // 초기값 캡처 중인지다(host 호출·캡처 불가 언어 함수가 막힌다 — ScriptRuntime 9절).
    bool capturing_ = false;
    // 캡처 중인 값(초안 테이블 — EI2f9 f9-D3)이다. 캡처 밖이면 null.
    VmInitialValues* capture_ = nullptr;
    // 캡처 중 handle이 초안이면 그 번호, 아니면 NoBytecodeIndex다.
    uint32 DraftIndex(uint64 handle) const noexcept;
    // 관찰 문맥(b2-D7): 실행 조각의 instance handle이다. 실행 조각 밖(host가 직접 부른 조회 등)과
    // instance 없는 호출은 0이다 — 파괴 대기 객체는 보이지 않는다.
    uint64 CurrentViewer() const noexcept {
        return currentInstance_ < instances_.Size() ? instances_[currentInstance_].handle : 0;
    }

    // VM 마커로 파괴 대기인 instance의 handle을 viewer 밖에서 숨기는지다(단독 VM — 묶음은 자기).
    // 파괴 대기 instance가 없으면 찾지 않는다.
    bool HiddenPending(uint64 handle, uint64 viewer) const noexcept;
    // instance가 파괴 대기인지다(VM 마커 또는 host IsPendingDestroy — VM이 고르는 진입의
    // admission).
    bool InstancePending(uint32 instance) const noexcept;
    // 초안 draft에 SETF 쓰기를 기록한다(link는 SETF를 실행한 모듈, ref는 Field 참조 번호, values·
    // buffers는 bank의 값 slots개). 반환: fault 종류(초안 모듈이 아니거나 Ref 값이 초안이면
    // ContractViolation), 할당 실패는 error.
    VmFaultKind RecordDraftWrite(uint32 draft, const VmLinkedModule& link, uint32 ref, bool local,
                                 uint32 bank, const uint64* values, VmBuffer* const* buffers,
                                 uint32 slots, ErrorCode& error) noexcept;
    // 캡처 끝: 초안마다 handle이 놓인 refs 자리가 정확히 하나인지 보고 그 자리를 0으로 비운다
    // (아니면 거짓 — NeedsInit).
    bool SealDrafts(VmInitialValues& values) noexcept;
    // 두 캡처의 초안이 같은지다(비결정 검사).
    bool SameDrafts(const VmInitialValues& left, const VmInitialValues& right) const noexcept;

    // module·classIndex 클래스 사슬(파생 → 기반)을 모은다(Chain과 같다 — instance 없이).
    uint32 ChainOf(const VmLinkedModule& module, uint32 classIndex,
                   const VmLinkedModule* (&modules)[MaxBaseDepth],
                   uint32 (&classes)[MaxBaseDepth]) const noexcept;
    // handle에 0·null 저장소의 instance를 만든다(CreateInstance·AttachInstance의 공통 — 검사 포함).
    // requireAlive면 host의 생존 판정을 요구한다(AttachInstance는 생성 중 객체라 보지 않는다).
    Result<uint32> NewInstance(uint64 handle, const VmLinkedModule& module, uint32 classIndex,
                               bool requireAlive) noexcept;
    // instance 사슬의 `$init`을 기반 먼저 돌린다(첫 fault에서 멈춘다 — 결과는 init).
    Result<void> RunInitializers(uint32 instance, VmCallResult& init) noexcept;
    // instance가 지금 열린 spawn 범위에서 붙었는지다(실행 중 진입 허용 — 29.18절 b-D3).
    bool InOpenSpawn(uint32 instance) const noexcept;
    // 실행 중이면 중첩 진입(CallNested), 아니면 Call이다(hook·`$init` 사슬이 쓴다).
    Result<VmCallResult> Enter(const VmLinkedModule& module, uint32 function,
                               Span<const uint64> scalars, Span<const uint64> refs,
                               Span<VmBuffer* const> buffers, const VmLimits& limits) noexcept;
    // 캡처 한 번이다: 참이면 values에 캡처했고, 거짓이면 fault·막힌 호출(NeedsInit)이다.
    Result<bool> CaptureOnce(const VmLinkedModule& module, uint32 classIndex,
                             VmInitialValues& values) noexcept;

    // 필드 쓰기(SETF)가 instance 저장소 at부터 slots를 썼다: 쓰기 bit를 표시한다(`$init` 밖 —
    // SparksReload K5).
    void MarkWritten(uint32 instance, uint32 bank, uint32 at, uint32 slots) noexcept;
    // MarkWritten의 bit 설정 본체다(initializing 검사 없음 — 생성 인자 쓰기, f9-D9).
    void SetWrittenBits(uint32 instance, uint32 bank, uint32 at, uint32 slots) noexcept;
    bool initializing_ = false; // CreateInstance의 `$init`(쓰기 bit를 표시하지 않는다)
    // link를 직접 참조하는 것이 있는지다(번역 경로 제외).
    bool Uses(const VmLinkedModule* link) const noexcept;
    void PruneRetired() noexcept;
    // handler의 연결 key다(이벤트 또는 Changed·원소 이벤트의 감시 필드).
    VmEventKey HandlerKey(const VmLinkedModule& module, uint32 handler) const noexcept;
};

} // namespace rocks::sparks
