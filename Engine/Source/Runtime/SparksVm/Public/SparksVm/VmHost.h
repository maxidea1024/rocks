#pragma once

#include <Core/Containers/Array.h>
#include <Core/Text/StringBuilder.h>
#include <SparksVm/Bytecode.h>
#include <SparksVm/VmBuffer.h>

// VM과 엔진(host) 사이의 경계다(Docs/Design/SparksVm.ko.md 6절, LC5d). 모듈은 실행 전에
// LinkModule로 host에 묶고(못 묶는 참조가 있으면 로드 거부), 실행 중의 객체 필드·native 함수·문맥
// 이름·리터럴은 VmHost를 부른다.
//
// 사용 예:
//   VmLinkedModule linked(allocator);
//   StringBuilder<256> reason(allocator);
//   if (auto linkedOk = LinkModule(module, &host, linked, reason); !linkedOk) {
//       // reason: "ref 3 (native AudioSystem.StartLoop): ..."
//   }
//   VmExecution execution(allocator);
//   auto called = execution.Call(linked, function, scalars, refs, buffers);

namespace rocks::sparks {

class VmExecution;
struct VmFault;
enum class VmFaultKind : uint8;

// 링크가 host에 묶는 언어 함수인지다(`Time.Delta`·`Saves.Save` 등, 타입 인자는 떼고 본다). 거짓이면
// VM이 스스로 맡거나 모르는 이름이다.
ROCKS_SPARKSVM_API bool IsHostLanguageFunction(StringView name) noexcept;

// host 묶기 요청 하나다(참조 테이블 항목 하나 — 6.1절).
struct VmBindRequest {
    BytecodeRefKind kind = BytecodeRefKind::NativeFunction;
    uint32 ref = 0;  // 참조 번호(진단용)
    StringView name; // 표시 이름(`AudioSystem.StartLoop`·`World`·`Tag`)
    // NativeFunction·Field·LanguageFunction(host 언어 함수 — ScriptRuntime 22절 a-D3)의 피연산자
    // 서술자(6a절 문법, 없으면 빈 글자)
    StringView descriptor;
    StringView literal;        // Literal의 글자(`"Game.Door"`의 내용)
    StringView namedArguments; // Literal의 이름 지정 인자 테이블(`이름=bank글자;…`, 없으면 빈 글자)
    StringView typeArgument;   // 타입 인자를 단 호출의 첫 타입 인자 이름(`Find<Hp>` → `Hp`)
    // 그 타입 인자 Type 참조의 ID다(BytecodeRef::id — Sparks 클래스는 manifest TypeId, 발급 대기는
    // 0, ScriptRuntime 19.7절 f2c-D2). host가 generic 엔진 함수의 첫 ClassRef 인자로 넣는다.
    BytecodeStableId typeArgumentId{};
    // 엔진 선언 참조의 선언 ID와 주인 TypeId(BytecodeRef::id·owner — 형식 8, Sparks 선언은 0).
    BytecodeStableId id{};
    BytecodeStableId owner{};
    // 계산 속성 Field 참조의 getter·setter FunctionId(BytecodeRef::getter·setter — 형식 10)다.
    BytecodeStableId getter{};
    BytecodeStableId setter{};
    // Field·StructField 참조를 모듈이 쓰는지다(SETF·SETSF의 EXTRA 참조 — 링크가 명령을 훑어 정한다,
    // ScriptRuntime 10장 g-D6). initialized는 NEWC·NEWS 바로 뒤 그 결과 레지스터에 잇는 생성 쓰기,
    // written은 그 밖의 일반 쓰기다. host는 일반 쓰기 참조를 읽기 노출 선언에 묶지 않는다.
    bool written = false;
    bool initialized = false;
    // 엔진 선언 Field 참조를 `on X.F.Changed`가 감시하는지다(handler 경로의 마지막 마디 — 링크가
    // 정한다, ScriptRuntime 18절 e1-D1). host는 이때 Changed 소스를 묶어 changes·eventKey를
    // 돌려준다(통지 대상이 아닌 필드는 거부).
    bool changed = false;
};

// host가 돌려준 묶음이다. id는 host가 정하는 번호이고 VM은 해석하지 않는다. bank·slots는
// Field·Context·Literal 값의 배치다(Context는 Ref 1 slot이어야 한다 — 링크가 본다).
// 이벤트·필드의 정규 key다(SparksRuntime 2.3절): 선언한 모듈의 경로(엔진 선언은 빈 글자)와
// `Class.Member` 이름. 모듈 사이에서 같은 선언은 같은 key다. host가 묶은 엔진 Event는 host가 준
// key다(VmHostBinding::eventKey).
struct VmEventKey {
    StringView path;
    StringView name;

    bool operator==(const VmEventKey& other) const noexcept {
        return path == other.path && name == other.name;
    }
};

struct VmHostBinding {
    uint64 id = 0;
    uint8 bank = 0;
    uint8 slots = 0;
    // 엔진 struct 필드(StructField)의 struct payload 안 절대 slot 위치(bank 묶음 Scalar·Ref·Buf 순
    // — TYPE 필드와 같은 규칙, 6.5절).
    uint16 offset = 0;
    // 엔진 struct 타입(Type)의 bank별 slot 수(0이면 struct가 아니다 — 객체·enum 타입).
    uint16 structSlots[BytecodeBankCount] = {};
    // 엔진 Event 참조의 정규 key다(ScriptRuntime 13장 d1-D2 — name이 비지 않아야 한다). 글자는 host
    // 저장소에 있고 링크한 모듈·그 모듈이 낸 항목보다 오래 산다. VM은 그 참조의 대조 key를 이것으로
    // 바꾼다(참조 이름만 다른 두 모듈의 같은 이벤트가 같은 key). 감시 Field 참조(changed 요청)도
    // 같다 — Changed 항목의 대조 key다.
    VmEventKey eventKey;
    // 감시 Field 참조의 host Changed 소스 번호다(0이 아님 — 엔진 Event 묶음 id와 같은 번호 공간,
    // ScriptRuntime 18절 e1-D2). VM은 Changed 연결의 host 통지 묶음으로 쓴다.
    uint64 changes = 0;
};

class VmLinkedModule;

// 가상 호출의 대상이다(6.5절): Sparks 함수(링크된 모듈과 함수 번호) 또는 native(묶음 번호).
struct VmVirtualTarget {
    const VmLinkedModule* module = nullptr; // Sparks 함수면 그 모듈
    uint32 function = NoBytecodeIndex;
    bool native = false;
    uint64 binding = 0; // native면 CallNative에 줄 묶음 번호
};

// host 호출 하나의 창과 도구다. 창은 bank별 연속 slot이다: CALLN·NEWLIT은 이 frame의 할당 수부터
// frame 끝까지(인자는 수신자 먼저 bank별로 앞에서부터, 결과는 결과 bank의 0번부터), GETF는 결과
// 레지스터 묶음, SETF는 값 레지스터 묶음(읽기만), GETCTX는 결과 Ref 하나다.
class VmSession;

// `Log.*` 기록의 수준이다(SparksVm 6a절 — 엔진 로그 연결은 ScriptRuntime 48장 35절).
enum class VmLogLevel : uint8 {
    Info,
    Warning,
    Error,
    Debug
};

ROCKS_SPARKSVM_API const char* VmLogLevelName(VmLogLevel level) noexcept;

// `Log.*`·`Assert` 메시지 하나의 위치다(ScriptRuntime 48장 35.2절 lg-D2): `CALLL` 명령의 모듈·함수·
// 주소·원문 위치와 실행 조각의 instance handle(session 밖·instance 없는 호출은 0). frame이 없거나
// 위치 표 밖이면 그 칸은 기본값이다. module은 빌린 포인터다(OnScriptLog 안에서만 쓴다).
struct VmLogSite {
    const VmLinkedModule* module = nullptr;
    uint32 function = NoBytecodeIndex; // 그 모듈의 함수 번호
    uint32 address = NoBytecodeIndex;  // 함수 첫 단어부터의 주소
    BytecodeLocation location;
    uint64 instance = 0;
};

// 무시한 요청의 위치별 기록이다(ScriptRuntime 42장 34.3절 ls3-D1): host가 VmHostCall::Ignore로 알린
// 요청의 (모듈과 그 링크 세대, 함수, 주소, reason)마다 첫 상세(원문 위치·instance handle)와 횟수다.
// fault가 아니다(격리 집계·결과에 들지 않는다 — SL 8.3절). 다시 링크한 새 revision은 새 위치다.
// module은 VmSession::FaultRecord와 같이 빌린 포인터다: 그 모듈을 session에서 빼거나 해제한 뒤에는
// 역참조하지 않는다(OnIgnored 안에서는 살아 있다).
struct VmIgnoredSite {
    const VmLinkedModule* module = nullptr;
    uint64 generation = 0;
    uint32 function = NoBytecodeIndex; // 그 모듈의 함수 번호
    uint32 address = NoBytecodeIndex;  // 함수 첫 단어부터의 주소
    uint32 reason = 0;                 // host 정의 번호(0 아님)
    BytecodeLocation location;
    uint64 instance = 0; // 첫 요청의 instance handle(없으면 0)
    uint64 count = 0;
};

// 실행을 끝낸 `try` 실패의 위치별 기록이다(SL 8.2절, ScriptRuntime 48장 35.4절 lg-D7):
// `Result`를 돌려주지 않는 함수·handler에서 `try`가 실패하면 그 실행이 끝난다. (모듈과 그 링크
// 세대, 함수, 주소)마다 첫 실패의 상세와 횟수다. fault가 아니다(격리 집계·Tryout 정지에 들지
// 않는다). module은 VmIgnoredSite와 같은 빌린 포인터다.
struct VmFailedTrySite {
    const VmLinkedModule* module = nullptr;
    uint64 generation = 0;
    uint32 function = NoBytecodeIndex; // 그 모듈의 함수 번호
    uint32 address = NoBytecodeIndex;  // 함수 첫 단어부터의 주소
    uint64 errorCode = 0;              // 첫 실패의 오류 코드(`Error` case 번호 + 1)
    BytecodeLocation location;
    uint64 instance = 0; // 첫 실패의 instance handle(없으면 0)
    uint64 count = 0;
};

class ROCKS_SPARKSVM_API VmHostCall final {
public:
    // 묶음 번호(VmHostBinding::id)다.
    uint64 Binding() const noexcept {
        return binding_;
    }

    Span<uint64> Scalars() const noexcept {
        return scalars_;
    }

    Span<uint64> Refs() const noexcept {
        return refs_;
    }

    // Buf 창이다. 쓰기는 PutBuffer로 한다(참조계수를 맞춘다).
    Span<VmBuffer* const> Buffers() const noexcept {
        return Span<VmBuffer* const>(buffers_.Data(), buffers_.Size());
    }

    // Buf 창 at에 value를 둔다(참조 하나를 넘겨받는다 — 이전 값은 놓는다). at이 창 밖이면 value를
    // 놓고 false다(host는 그때 ContractViolation을 돌려준다).
    bool PutBuffer(uint32 at, VmBuffer* value) noexcept;

    // InitializeStruct의 새 struct 버퍼다(Buf 멤버 기본값은 VmExecution::SetStructChild로 둔다 —
    // ScriptRuntime 12절 EI2f5a). 그 밖의 호출은 null이다.
    VmBuffer* StructBuffer() const noexcept {
        return struct_;
    }

    // 버퍼를 만들고 놓는 실행 문맥이다(NewString·NewContainer·Retain·Release).
    VmExecution& Execution() const noexcept {
        return *execution_;
    }

    // 할당자 실패를 알린다(실행은 Call의 OutOfMemory로 끝난다). 반환 값의 fault보다 앞선다.
    void Fail(ErrorCode error) noexcept {
        error_ = error;
    }

    ErrorCode Error() const noexcept {
        return error_;
    }

    // 요청을 받았지만 효과 없이 무시했다(fault 아님 — ScriptRuntime 42장 34.3절 ls3-D1). reason은
    // 0이 아닌 host 정의 번호다(VM은 뜻을 모른다). 호출이 fault·실패 없이 끝나면 VM이 그 위치를
    // 기록하고(VmSession::IgnoredSites — 같은 위치는 수만 센다) 처음이면 VmHost::OnIgnored를
    // 부른다. 두 번 부르면 마지막 값이다.
    //
    // 사용 예(엔진이 요청을 거부한 native 호출):
    //   if (refused) { call.Ignore(MyIgnoredReason); }
    void Ignore(uint32 reason) noexcept {
        ignored_ = reason;
    }

    uint32 Ignored() const noexcept {
        return ignored_;
    }

    // 이 호출을 낸 실행 조각의 관찰 문맥이다(VmHost::IsVisible의 viewer — ScriptRuntime 12장 15절
    // b2-D7). host가 VM 밖으로 나가는 참조(native 인자, 엔진 필드·struct·컨테이너 쓰기)를 스크립트
    // 관찰과 같은 규칙으로 변환할 때 쓴다. 없으면 0이다.
    uint64 Viewer() const noexcept;

private:
    friend class VmExecution;
    friend class VmSession;

    uint64 binding_ = 0;
    Span<uint64> scalars_;
    Span<uint64> refs_;
    Span<VmBuffer*> buffers_;
    VmBuffer* struct_ = nullptr;
    VmExecution* execution_ = nullptr;
    ErrorCode error_ = ErrorCode::None;
    uint32 ignored_ = 0;
};

// VM이 스스로 정한 VmIgnoredSite::reason이다(ScriptRuntime 58장 rp-D1). host 번호와 겹치지 않게 맨
// 위 bit가 1이고 나머지가 VmRpcDrop이다. 위치의 명령은 `CALLRPC`다.
inline constexpr uint32 VmRpcDropReason = 1u << 31;

// 부른 RPC의 본문이 돌지 않은 까닭이다. RefusedByValidate만 본문이 돌았다.
enum class VmRpcDrop : uint32 {
    NotSent,           // 이 기기에서 도는 것이 아닌데 보낼 길이 없다
    ReceiverGone,      // 수신 객체가 파괴됐거나 격리됐다
    SignatureChanged,  // 부른 뒤 reload가 매개변수를 바꿨거나 RPC를 없앴다
    ArgumentGone,      // null이면 안 되는 객체 인자가 파괴됐다
    BodyNotInBuild,    // 본문이 이 빌드에 없다(SL 14.7절)
    TooManyWaiting,    // 시작을 기다리는 호출이 상한에 닿았다
    RefusedByValidate, // `Validate:` 함수가 거짓이다(개발 빌드)
    Count
};

// 끝난 로드 요청의 결과다(SparksRuntime 2.6절, Docs/Design/ScriptRuntime/25-EI4-Plan.ko.md 29.11절
// a3a-D1). error가 0이면 성공이고 값은 value(Ref — 0이 아닌 객체·host 값) 또는 buffer(Buf — 예
// `Assets.LoadAll`의 `Array<T>`) 중 하나다. 아니면 `Error` case + 1이고 value·buffer는 비어 있다.
// buffer는 빌려 준다(VM이 보관하면 Retain — host는 자기 참조를 그대로 쥔다). 저장 요청은 값이
// 없거나(`LoadRequest<void>`) Scalar 1 slot이다(`LoadRequest<bool>` — Docs/Design/SaveGame.ko.md
// SV-D15).
enum class VmLoadValue : uint8 {
    Object, // value(Ref) 또는 buffer
    Scalar, // value가 Scalar 1 slot의 bit
    None    // 값이 없다
};

struct VmLoadOutcome {
    uint64 value = 0;
    VmBuffer* buffer = nullptr;
    uint64 error = 0;
    // 성공 값의 모양이다. 실패면 보지 않는다. 기다리는 쪽의 결과 타입과 다르면
    // ContractViolation이다.
    VmLoadValue kind = VmLoadValue::Object;
};

// 엔진 쪽 구현이다(SparksTestHost의 가짜 host, 엔진의 ScriptRuntime — EI2). 모든 함수는 스크립트
// 입력으로 Fatal하지 않는다: 계약 위반은 ContractViolation, 할당 실패는 call.Fail(SL 8.4절).
class ROCKS_SPARKSVM_API VmHost {
public:
    virtual ~VmHost() noexcept = default;

    // 참조 하나를 묶는다. 못 묶으면 오류와 사유(reason — 영어 한 줄)다. 서술자가 host 시그니처와
    // 다르면 거부한다(schema와 모듈이 어긋남).
    virtual Result<VmHostBinding> Bind(const VmBindRequest& request,
                                       StringBuilderBase& reason) noexcept = 0;
    // handle(0이 아님)이 Registry로 살아 있는 객체인지다(generation 대조). VM 장부(이벤트 대기
    // 발행자·전달 대상·이월 인자)가 쓴다. 스크립트 관찰은 IsVisible이다.
    virtual bool IsAlive(uint64 handle) noexcept = 0;
    // handle(0이 아님)의 파괴가 적용됐고 아직 정리 전인지다(Registry로는 Alive — SL 4.3절 적용
    // 시점). VM이 스스로 고르는 진입(재개·전달·대기 일치·reload 재시작)의 admission이 instance
    // 마커와 함께 본다. 기본 구현은 거짓이다(파괴 지연이 없는 host).
    virtual bool IsPendingDestroy(uint64 handle) noexcept;
    // handle 객체의 Random stream seed다(SL 6.3절). 0은 instance 없이 도는 실행(최상위 함수)의
    // session stream이다. 객체마다 처음 Random을 쓸 때 한 번 묻는다. 같은 실행을 되풀이하면 같은
    // 값을 돌려줘야 한다(주소·시각에서 만들지 않는다). 사용자 코드를 부르지 않는다. 기본 구현은
    // handle 값이다.
    virtual uint64 RandomSeed(uint64 handle) noexcept;
    // 스크립트가 handle(0이 아님)을 있음으로 읽는지다(ScriptRuntime 12장 15절 b2-D7): 살아 있고,
    // 파괴 대기가 아니거나 파괴 대기인 viewer(실행 조각의 instance handle — 없으면 0)와 같은 수명
    // 묶음(host가 정한다)이다. 기본 구현은 IsAlive다(파괴 지연이 없는 host). lease를 쥐지 않는
    // 조회여야 한다(관찰마다 불린다).
    virtual bool IsVisible(uint64 handle, uint64 viewer) noexcept;
    // 유지 자원(binding schema `held` 타입 — SL 7.1절)을 멈춘다(SparksRuntime 2.6절). 사용자 코드를
    // 부르지 않고 할당하지 않으며 실패하지 않는다(SL 9.1절). 이미 멈춘·죽은 handle도 받는다.
    virtual void ReleaseHeld(uint64 handle) noexcept = 0;
    // 로드 요청(SparksRuntime 2.6절 — LC6d5). 요청은 host 언어 함수 `Soft.Load<T>`(기대 타입 T —
    // Docs/Design/ScriptRuntime/25-EI4-Plan.ko.md 29.5절 a1-D2)가 만들어 요청 handle(LoadRequest —
    // 유지 자원: 멈추면 ReleaseHeld로 관심을 반환)을 돌려준다(생성은 실패하지 않는다 — 등록 실패는
    // 이미 끝난 실패 요청).
    // WatchLoad는 handle이 요청 인지와 끝났으면 결과(VmLoadOutcome — 성공 값은 Ref 또는 빌려 준
    // 버퍼)를 알려 준다. 끝나지 않았으면 host가 끝날 때 VmSession::CompleteLoad를 부른다.
    // WatchLoad는 조회다(사용자 코드·할당 없음). take면 결과를 꺼내는 기다림(`try await req` — SL
    // 7.3절 요청당 1회)이고 이미 꺼냈으면 Taken이다(All·Race 인자·IsDone은 take가 아니다). host는
    // 모든 요청을 언젠가 끝내야 한다(성공 값은 0이 아닌 객체 또는 버퍼). CompleteLoad는 game
    // thread에서, VmHost 콜백 밖에서 부른다.
    enum class LoadState : uint8 {
        NotRequest,
        Pending,
        Ready,
        Taken
    };
    virtual LoadState WatchLoad(uint64 request, bool take, VmLoadOutcome& out) noexcept = 0;
    // 문맥 객체 handle을 call.Refs()[0]에 둔다.
    virtual VmFaultKind GetContext(VmHostCall& call) noexcept = 0;
    // 살아 있는 object의 필드를 창에 둔다(Buf는 PutBuffer로).
    virtual VmFaultKind GetField(VmHostCall& call, uint64 object) noexcept = 0;
    // 살아 있는 object의 필드를 창의 값으로 바꾼다(Buf를 보관하면 Retain).
    virtual VmFaultKind SetField(VmHostCall& call, uint64 object) noexcept = 0;
    // native 함수(CALLN)와 host 언어 함수(LanguageFunction 묶음의 CALLL — `Tag.Find`·`TagSet.Has`
    // 등, ScriptRuntime 22절 a-D3)를 부른다. 창은 CALLN과 같고, 값을 바꾸는 언어 메서드는 바뀐
    // 수신자를 그 bank 창 0번에 둔다(6a절).
    virtual VmFaultKind CallNative(VmHostCall& call) noexcept = 0;
    // 리터럴 값을 결과 bank 창 0번에 만든다(이름 지정 인자는 창에 있다) 부작용 없는 결정적
    // 생성이어야 한다(Registry·session 상태를 바꾸지 않고 같은 입력에 같은 값 — 초기값 캡처가 이
    // 호출을 허용한다, ScriptRuntime 9절).
    virtual VmFaultKind MakeLiteral(VmHostCall& call) noexcept = 0;

    // ---- LC5d2(6.5절) — 기본 구현은 계약 위반·거짓·0 값이다. ----
    // CALLV의 살아 있는 수신자 receiver(창 Ref 0번)와 묶음(call.Binding())의 대상을 target에 둔다.
    virtual VmFaultKind ResolveVirtual(VmHostCall& call, uint64 receiver,
                                       VmVirtualTarget& target) noexcept;
    // 살아 있는 handle이 묶은 타입(Type 묶음 번호)인지다(CAST — `as?`).
    virtual bool IsA(uint64 handle, uint64 type) noexcept;
    // 새 엔진 struct의 schema 기본값을 채운다(call.Scalars()·Refs()가 그 struct의 Scalar·Ref 구역,
    // Buf 필드는 null로 시작하고 host가 call.StructBuffer()에 SetStructChild로 둔다 — ScriptRuntime
    // 12절 EI2f5a).
    virtual VmFaultKind InitializeStruct(VmHostCall& call) noexcept;
    // Name·Tag 값(이름 번호 — 0은 없음)의 표기를 붙인다. 모르는 값은 false(ContractViolation).
    virtual bool AppendName(uint64 value, StringBuilderBase& out) noexcept;
    // 엔진 enum(Type 묶음 type)의 case 이름을 붙인다. 모르는 값은 false(ContractViolation).
    virtual bool AppendEnumName(uint64 type, uint64 value, StringBuilderBase& out) noexcept;

    // ---- ScriptRuntime 9절(EI2d1) — 기본 구현은 아무것도 하지 않는다. ----
    // 같은 모듈 Sparks 클래스 필드의 SETF가 handle instance의 값을 바꿨다(같은 값이면 부르지 않는다
    // — Scalar·Ref 비트, Buf는 값 비교). module은 실행 중 모듈, field는 그 모듈의 CLAS 필드 절대
    // 번호(classIndex 클래스 범위 안)다. `$init`·초기값 캡처·reload 기본값 계산에서는 부르지
    // 않는다. VM을 다시 부르지 않고 할당하지 않는다(마커만 — 통지는 VM 진입이 끝난 뒤 host가 한다).
    virtual void OnFieldWritten(uint64 handle, const VmLinkedModule& module, uint32 classIndex,
                                uint32 field) noexcept;

    // ---- ScriptRuntime 55장 13b-D6 — 기본 구현은 None이다. ----
    // 켜져 있으면 OnFieldWritten을 부를 쓰기마다, 값을 바꾸기 직전에 OnFieldWriting을 부른다. 게임
    // World의 쓰기는 이 분기 하나만 더 치른다.
    bool WatchesFieldWrites() const noexcept {
        return watchesFieldWrites_;
    }

    void SetWatchesFieldWrites(bool watches) noexcept {
        watchesFieldWrites_ = watches;
    }

    // None이 아니면 값을 바꾸지 않고 실행이 그 fault로 끝난다. VM을 다시 부르지 않는다.
    virtual VmFaultKind OnFieldWriting(uint64 handle) noexcept;

    // ---- ScriptRuntime 12절 EI2f9(f9-D3) — 기본 구현은 0(component 초안을 받지 않는다). ----
    // 초기값 캡처 중 `NEWC`(소유 component 필드 초기값)가 만드는 초안 index(캡처 한 번 안에서
    // 0부터)의 handle이다. Registry handle이 될 수 없는 0 아닌 값이어야 하고(IsAlive가 거짓 — VM은
    // 초안을 생존 검사에 넘기지 않는다) 같은 index에 같은 값이어야 한다(두 번 캡처 비교). 0이면
    // NEWC가 ContractViolation이다(캡처는 NeedsInit). VM을 다시 부르지 않고 할당하지 않는다.
    virtual uint64 ComponentDraftHandle(uint32 index) noexcept;

    // ---- ScriptRuntime 13장 EI3d1(d1-D3) — 기본 구현은 성공·아무것도 하지 않는다. ----
    // host가 묶은 엔진 Event 참조(binding — Bind 결과 id)의 연결 하나가 생겼다: publisher의 그
    // 이벤트를 구독 instance 하나의 handler 하나가 듣는다(key는 정규 key). subscriber는 그 구독
    // instance의 handle이다(이벤트 대기는 대기를 만든 조각의 instance — 없으면 0, ScriptRuntime
    // 20장 24.8절 c3-D1). 연결 하나에 이것과 OnEventDisconnected가 한 번씩이다(host가 센다). 실패는
    // 할당 실패만이고 그 연결은 만들어지지 않는다(발행자가 빌려졌거나 죽은 상황은 host가 받아
    // 둔다). VM을 다시 부르지 않는다.
    virtual Result<void> OnEventConnected(uint64 publisher, uint64 subscriber, uint64 binding,
                                          const VmEventKey& key) noexcept;
    // 그 연결 하나가 없어졌다(소스 변경·Detach·격리 구독자·reload 확정·CloseSession·
    // DisconnectPublisher). subscriber는 연결 때와 같은 handle이다. VM을 다시 부르지 않는다.
    virtual void OnEventDisconnected(uint64 publisher, uint64 subscriber, uint64 binding) noexcept;

    // ---- ScriptRuntime 13장 EI3d2d(17.6절) — 기본 구현은 None(아무것도 하지 않는다). ----
    // Sparks가 선언한 이벤트(정규 key 경로가 비지 않은 것)를 `EMIT`이 큐에 넣기 **전에** 부른다(C++
    // 구독자 동기 전달 — d2-D6). call의 창은 인자만이다: Scalar·Buf는 `EMIT` 창, Ref는 발행자(창
    // Ref 0번)를 뺀 나머지다. publisher는 발행자 Ref 값(0 아님)이고 key는 정규 key다. 결과는 native
    // 호출과 같다: fault면 그 조각의 fault, call.Fail이면 실행 실패다. 재진입 규칙도 native 호출과
    // 같다(VM 실행 중 — 수명 통로·Call은 거부, PostNative는 실행 중 길). 돌아온 뒤 VM은 같은
    // register 창으로 큐에 넣으므로, 이 안에서 register bank를 늘리는 VM 경로(Sparks 함수 실행)를
    // 부르지 않는다 — 위 거부가 막는다.
    virtual VmFaultKind OnScriptEventEmitted(VmHostCall& call, uint64 publisher,
                                             const VmEventKey& key) noexcept;
    // 실행 조각 하나가 끝났다(조각의 Changed 판정 앞 — ScriptRuntime 18절 e1b). host는 조각 동안
    // 바뀌었을 수 있는 엔진 값을 판정해 VmSession::PostNative로 넣는다 — 이 안의 PostNative는 실행
    // 중 길이다(지금 조각 깊이 + 1, 같은 루트, 같은 진입이 전달한다). suppressed면 Changed 억제
    // 문맥(초기화·Awake·Enable·Disable·Destroy)의 조각이다. 사용자 Sparks 코드를 부르지 않는다
    // (값 읽기의 계산 속성 getter만). 기본 구현은 아무것도 하지 않는다.
    virtual void OnFragmentEnded(bool suppressed) noexcept;

    // ---- ScriptRuntime 42장 34.3절 ls3-D1 — 기본 구현은 아무것도 하지 않는다. ----
    // VmHostCall::Ignore로 알린 요청의 위치를 처음 기록했다(위치마다 한 번 — 같은 위치의 다음
    // 요청은 VmSession::IgnoredSites의 count만 는다). session 없는 실행 문맥은 테이블이 없어
    // 요청마다 부른다(count 1). host는 여기서 위치를 붙여 한 번 알린다. VM을 다시 부르지 않는다.
    virtual void OnIgnored(const VmIgnoredSite& site) noexcept;

    // ---- ScriptRuntime 48장 35.4절 — 기본 구현은 아무것도 하지 않는다. ----
    // session이 새 fault 위치를 기록했다(lg-D6 — 위치·종류마다 한 번, 다음 fault는
    // VmSession::Faults의 count만 는다). instance는 그 handle이다(없으면 0). fault.module은 이 호출
    // 동안 살아 있다. host는 여기서 한 번 알린다. VM을 다시 부르지 않는다.
    virtual void OnFault(const VmFault& fault, uint64 instance) noexcept;
    // `try` 실패가 실행을 끝낸 위치를 처음 기록했다(lg-D7 — 위치마다 한 번, 다음 실패는
    // VmSession::FailedTrySites의 count만 는다). VM을 다시 부르지 않는다.
    virtual void OnTryFailed(const VmFailedTrySite& site) noexcept;

    // ---- ScriptRuntime 48장 35.2절 lg-D1 ----
    // 스크립트가 `Log.*`(또는 실패한 `Assert`의 메시지)를 남겼다. true면 host가 받았다 — VM은 실행
    // 기록(VmExecution::LogCount)에 남기지 않는다. false면 실행 기록에 남긴다(기본 구현 — 단독
    // VM·시험 host). message는 스크립트 문자열 그대로이고 이 호출 동안만 유효하다. VM을 다시 부르지
    // 않는다.
    virtual bool OnScriptLog(const VmLogSite& site, VmLogLevel level, StringView message) noexcept;

    // ---- ScriptRuntime 58장(RPC) — 기본 구현은 네트워크가 없는 host다. ----
    // receiver가 부른 RPC의 본문이 이 기기에서 도는지다. 거짓이면 VM이 버리고 OnIgnored로 알린다.
    virtual bool RunsRpcHere(uint64 receiver, BytecodeRpcTarget target) noexcept;
    // receiver(살아 있다)가 곧 시작할 것이라 RPC 본문이 기다려야 하는지다. root에는 순서를 함께
    // 지키는 묶음(Actor)의 handle을 둔다. 기다리지 않을 때도 둔다. 기본 구현은 receiver가 묶음이고
    // 기다리지 않는다. 기다리던 것은 VmSession::RunWaitingRpcs가 돌린다.
    virtual bool RpcWaits(uint64 receiver, uint64& root) noexcept;
    // RPC 본문(개발 빌드는 그 앞의 검증 함수부터)을 부르기 바로 앞과 뒤다. 짝을 맞춰 한 번씩
    // 부르고 겹치지 않는다. VM을 다시 부르지 않는다.
    virtual void BeginRpc(uint64 receiver, BytecodeRpcTarget target) noexcept;
    virtual void EndRpc() noexcept;
    // 지금 도는 RPC가 네트워크로 온 것인지다(`FromNetwork`). 도는 RPC가 없으면 거짓이다.
    virtual bool IsRpcFromNetwork() noexcept;

private:
    bool watchesFieldWrites_ = false;
};

// 링크된 모듈이다: 모듈과 host, 참조 번호별 묶음. 모듈과 host는 이 객체보다 오래 살아야 한다.
class VmLinkedModule final {
public:
    explicit VmLinkedModule(Allocator& allocator) noexcept
        : hosts_(allocator), languageIndex_(allocator), languages_(allocator), imports_(allocator),
          shapes_(allocator), localFields_(allocator), keys_(allocator) {
    }

    VmLinkedModule(const VmLinkedModule&) = delete;
    VmLinkedModule& operator=(const VmLinkedModule&) = delete;

    const BytecodeModule& Module() const noexcept {
        return *module_;
    }

    VmHost* Host() const noexcept {
        return host_;
    }

    // 다른 모듈 함수·Sparks 필드 참조를 모두 풀었는지다(LinkImports — 6.5절, ScriptRuntime 34장
    // 32.92절 EI6e4). 풀기 전에는 Call이 거부한다.
    bool ImportsLinked() const noexcept {
        return importsLinked_;
    }

    // LinkModule이 성공했는지다(실패한·링크하지 않은 객체는 Call이 거부한다 — LC5d1 리뷰).
    bool Linked() const noexcept {
        return linked_;
    }

    // ref의 host 묶음이다(host가 묶지 않는 참조는 0).
    const VmHostBinding& HostBinding(uint32 ref) const noexcept {
        return hosts_[ref];
    }

private:
    friend class VmDebugger;
    friend class VmExecution;
    friend class VmSession;
    friend ROCKS_SPARKSVM_API Result<void> LinkModule(const BytecodeModule& module, VmHost* host,
                                                      VmLinkedModule& out,
                                                      StringBuilderBase& reason) noexcept;
    friend ROCKS_SPARKSVM_API Result<void> LinkImports(Span<VmLinkedModule* const> modules,
                                                       StringBuilderBase& reason) noexcept;
    friend ROCKS_SPARKSVM_API Result<void> LinkImports(Span<VmLinkedModule* const> modules,
                                                       Span<const VmLinkedModule* const> targets,
                                                       StringBuilderBase& reason) noexcept;

    // 다른 모듈 함수·Sparks 필드 참조의 대상이다(참조 번호별 — ImportedFunction이나 `<경로>:`
    // Field가 아니면 비었다, Field면 function이 NoBytecodeIndex — EI6e4). generation은 푼 때의 대상
    // 링크 세대다: 대상을 다시 링크하면 세대가 바뀌어 CALL·필드 명령이 ContractViolation이다.
    struct Import {
        const VmLinkedModule* module = nullptr;
        uint32 function = NoBytecodeIndex;
        uint64 generation = 0;
    };

    // Sparks 클래스 필드 참조의 로컬 묶음이다(SparksRuntime 2.2절 — host에 묻지 않는다). 같은
    // 모듈 필드는 이 모듈의 클래스, 다른 모듈 필드(`<경로>:Class.Field` — EI6e4)는 imports_[ref]
    // 모듈의 클래스다(FieldOwner).
    struct LocalField {
        uint32 classIndex = NoBytecodeIndex; // NoIndex면 로컬 필드가 아니다
        uint8 bank = 0;
        uint8 slots = 0;
        uint32 offset = 0; // 클래스 구역 안 위치
        bool held = false; // 유지 자원 필드(쓰기가 이전 값을 해제 — SparksRuntime 2.6절)
        uint32 field = NoBytecodeIndex; // CLAS 필드 절대 번호(OnFieldWritten — ScriptRuntime 9절)
        // 표준 복제 컨테이너 필드의 원소 수 상한이다(`MaxCount:`, 생략하면 1,024 — 56장 7b-D31).
        // 다른 필드는 0이다.
        uint32 elementLimit = 0;
    };

    // ImportedFunction·VirtualFunction 참조 서술자의 함수 모양(bank별 매개변수 slot 수와 반환 —
    // 6.5절 모양 대조)이다.
    struct Shape {
        uint16 parameters[BytecodeBankCount] = {};
        uint8 returnBank = 0;
        uint8 returnSlots = 0;
        bool valid = false;
    };

    // ref(classIndex가 있는 LocalField)의 클래스를 가진 링크다: 같은 모듈 필드면 이 객체, 다른
    // 모듈 필드면 LinkImports가 푼 대상이다. 대상이 그 뒤 다시 링크됐거나(세대가 다르다), 이
    // 모듈이나 대상의 import를 풀지 않았거나, host가 다르면 null이다(그 명령은 ContractViolation —
    // 함수 import의 CALL과 같다).
    const VmLinkedModule* FieldOwner(uint32 ref) const noexcept;

    // 다른 모듈 Sparks 필드 참조 ref(member는 `Class.Field`)를 target의 선언 클래스 필드로 묶는다
    // (LinkImports — EI6e4 e4-D3). 실패는 InvalidArgument와 reason 한 줄이다.
    Result<void> LinkForeignField(uint32 ref, const VmLinkedModule& target, StringView member,
                                  StringBuilderBase& reason) noexcept;

    const BytecodeModule* module_ = nullptr;
    VmHost* host_ = nullptr;
    Array<VmHostBinding> hosts_;
    // host가 묶은 언어 함수의 languageIndex_ 마커다(묶음은 hosts_ — ScriptRuntime 22절 a-D3).
    static constexpr uint32 HostLanguageIndex = NoBytecodeIndex - 1;

    // 언어 함수 묶음(참조 번호 → languages_의 묶음 번호, 언어 함수가 아니거나 묶지 않은 host 언어
    // 함수면 NoBytecodeIndex, host가 묶었으면 HostLanguageIndex). 묶음 모양은 VM 안의 것이라 단어
    // 배열로 둔다.
    Array<uint32> languageIndex_;
    Array<uint64> languages_;
    Array<Import> imports_;
    Array<Shape> shapes_;
    Array<LocalField> localFields_;
    Array<VmEventKey> keys_; // Event·Field 참조의 정규 key(그 밖은 빈 글자)
    bool importsLinked_ = false;
    bool linked_ = false;
    uint64 generation_ = 0; // LinkModule마다 바뀐다(이 객체를 가리키는 import의 무효화)
};

// verifier를 통과한 module의 참조를 모두 묶는다(6.1절). host가 nullptr이면 host가 묶어야 하는
// 참조(native·엔진 필드·문맥·리터럴)가 있을 때 거부한다. 다른 모듈 함수(`ImportedFunction`)와
// 다른 모듈 Sparks 필드(`<경로>:Class.Field` — ScriptRuntime 34장 32.92절 EI6e4)는 묶지 않고
// LinkImports에 남긴다(ImportsLinked가 거짓). out은 이전 내용을 버린다. 실패: 못 묶은 참조가
// 있거나 필드 명령의 bank·slot 수가 묶음과 다르면 InvalidArgument(reason에 `ref <번호> (<종류>
// <이름>): <사유>` 또는 `function <이름> word <주소>: <사유>`), 할당 실패는 OutOfMemory.
ROCKS_SPARKSVM_API Result<void> LinkModule(const BytecodeModule& module, VmHost* host,
                                           VmLinkedModule& out, StringBuilderBase& reason) noexcept;

// 링크된 modules의 다른 모듈 함수 참조(`<import 경로>:Owner.Name`)를 modules 안의 함수로, 다른 모듈
// Sparks 필드 참조(`<경로>:Class.Field`)를 그 모듈의 선언 클래스 필드로 푼다(6.5절, ScriptRuntime
// 34장 32.92절 EI6e4 — 순환 import도 된다). 모든 module은 링크에 성공했고 같은 host여야 한다. 대상
// 모듈을 다시 링크하면 그 import는 무효가 되어 부르거나 그 필드를 쓰면 ContractViolation이다 —
// 다시 LinkImports한다. 모듈들은 실행 동안 살아 있어야 한다. 함수는 대상의 함수 테이블 모양(bank별
// 매개변수 수·반환 bank·slot 수)이, 필드는 서술자 `>T`의 bank·slot 수와 그 참조를 쓰는 필드
// 명령의 bank·slot 수가 대상 필드와 같아야 한다. 실패: 대상 모듈·함수·클래스·필드가 없거나 모양이
// 다르면 InvalidArgument(reason에 `ref <번호> (<종류> <이름>): <사유>` 또는 `function <이름> word
// <주소>: <사유>`), 할당 실패는 OutOfMemory. 모든 module의 ImportsLinked가 참이 된다.
ROCKS_SPARKSVM_API Result<void> LinkImports(Span<VmLinkedModule* const> modules,
                                            StringBuilderBase& reason) noexcept;

// modules의 import만 modules와 targets 안의 함수로 푼다(SparksReload 6절 LC7c2b — reload 묶음의 새
// revision을 묶음 밖 지금 모듈에 잇는다). targets는 이름 찾기 대상일 뿐 바꾸지 않는다(그 import·
// 세대 그대로). 조건·실패는 위와 같다(targets도 같은 host로 링크돼 있어야 한다).
ROCKS_SPARKSVM_API Result<void> LinkImports(Span<VmLinkedModule* const> modules,
                                            Span<const VmLinkedModule* const> targets,
                                            StringBuilderBase& reason) noexcept;

} // namespace rocks::sparks
