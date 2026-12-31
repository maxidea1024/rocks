#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <SparksVm/Opcode.h>

// 모듈 하나의 bytecode다(Docs/Design/SparksBytecode.ko.md 4절, LC4b). 컴파일러가 만들고 `.sparkc`
// 읽기(LC4c)·verifier·interpreter(LC5)가 읽는 형식의 메모리 표현이다. 표는 모두 모듈 하나에 하나씩
// 있고(상수·문자열·참조·switch·await 지점) 함수는 그 구간을 가리킨다. 같은 입력이면 표의 내용과
// 순서가 같다(결정적).
//
// 수명·스레드: 표는 생성 allocator를 빌린다. 다 만든 모듈은 여러 스레드가 읽어도 된다.

namespace rocks::sparks {

// 레지스터 bank 번호다(배열 첨자).
enum class BytecodeBank : uint8 {
    Scalar,
    Ref,
    Buf
};

inline constexpr uint32 BytecodeBankCount = 3;

// content·interface hash의 byte 수다(SHA-256).
inline constexpr usize BytecodeHashBytes = 32;

// 표 번호가 없음을 나타낸다.
inline constexpr uint32 NoBytecodeIndex = NumericLimits<uint32>::Max();

// 참조 표 항목의 종류다(실행 중 결정·연결하는 이름). LC4d가 안정 ID를 더한다.
enum class BytecodeRefKind : uint8 {
    Function,         // 같은 모듈 함수(detail = 함수 표 번호)
    ImportedFunction, // 다른 모듈의 Sparks 함수
    VirtualFunction,  // open·override·interface 메서드(실행 중 수신자 타입으로 결정)
    NativeFunction,   // 엔진 schema 함수
    LanguageFunction, // 언어 함수(부록 B — Math·Log·Delay…)
    RpcFunction,      // RPC 송신 대상
    Field,            // 객체(class·엔진 object) 필드
    StructField,      // struct 값의 필드
    Type,             // 타입(생성·`as?`·enum 이름)
    Event,            // 이벤트(멤버·확장·엔진)
    Context,          // 문맥 이름(`World`·`Time`…)
    Literal,          // 검증 리터럴(name = 종류, detail = 글자의 문자열 번호)
    // 엔진 함수의 C++ 기반 구현(`base.F(...)` — 형식 21, ScriptRuntime 41장 33.8.2). CALLN이
    // 부르고 host가 `FunctionCall::InvokeBase`로 묶는다. id·owner는 NativeFunction과 같다.
    NativeBaseFunction
};

ROCKS_SPARKSVM_API const char* BytecodeRefKindName(BytecodeRefKind kind) noexcept;

// 참조 표 항목이다. 이름은 표시 이름이며 다른 모듈의 Sparks 선언은 `<import 경로>:` 접두를 붙인다
// (같은 이름의 두 모듈 선언을 구별한다 — LC4d가 안정 ID를 더한다).
// 선언의 안정 ID다(SparksBytecode 6.1절 — manifest `id`의 32자리 hex 앞 16자리가 high, 뒤 16자리가
// low — 엔진 Guid와 같다). 발급 대기 선언은 0이다(형식 8 — ScriptRuntime SR-D3).
struct BytecodeStableId {
    uint64 high = 0;
    uint64 low = 0;

    bool IsZero() const noexcept {
        return high == 0 && low == 0;
    }
};

struct BytecodeRef {
    BytecodeRefKind kind = BytecodeRefKind::Function;
    uint32 name = NoBytecodeIndex; // 표시 이름(`Owner.Name`)의 문자열 번호
    // 종류별 보조 번호: Function은 함수 표 번호, Literal은 리터럴 글자의 문자열 번호, RpcFunction은
    // 매개변수 형태(BytecodeRpc::signature와 같은 글)의 문자열 번호, 타입 인자를 단
    // 호출(`Find<Hp>`)은 첫 타입 인자의 Type 참조 번호.
    uint32 detail = NoBytecodeIndex;
    // Literal: 이름 지정 인자 표(문자열 번호 — `이름=bank글자;…`, 창에 놓는 순서), 없으면 NoIndex.
    uint32 arguments = NoBytecodeIndex;
    // 엔진 선언 참조(NativeFunction·Field·StructField·Type·Event가 엔진 schema를 가리킬 때)의 선언
    // ID(FunctionId·FieldId·TypeId)와 주인 TypeId(타입 참조는 0)다 — host가 ID로 묶는다(형식 8 —
    // ScriptRuntime SR-D3·SR-D4). Sparks 선언 참조는 0이다. `Asset(...)` 리터럴 참조의 id는 대상
    // 에셋 타입 TypeId다(owner 0 — ScriptRuntime 25장 29.16절 a3c2-D1).
    BytecodeStableId id{};
    BytecodeStableId owner{};
    // 계산 속성 Field 참조의 getter·setter FunctionId다(형식 10 — ScriptRuntime 12절 EI2f7). 계산
    // 속성이면 id는 0이고 getter는 0이 아니며 owner가 있다(setter는 읽기 전용이면 0). 그 밖의
    // 참조는 둘 다 0이다(verifier가 본다).
    BytecodeStableId getter{};
    BytecodeStableId setter{};
};

// 참조 종류가 엔진 선언 ID를 실을 수 있는지다(BytecodeRef::id·owner — 그 밖의 종류는 둘 다 0이고,
// Type은 owner가 0이다. 컴파일러가 이 규칙으로 채우고 verifier가 본다).
constexpr bool BytecodeRefCarriesStableId(BytecodeRefKind kind) noexcept {
    return kind == BytecodeRefKind::NativeFunction || kind == BytecodeRefKind::Field ||
           kind == BytecodeRefKind::StructField || kind == BytecodeRefKind::Type ||
           kind == BytecodeRefKind::Event || kind == BytecodeRefKind::NativeBaseFunction;
}

// 명령 단어 하나의 원문 위치다(분리 디버그 정보 — 1부터 센 줄·열).
struct BytecodeLocation {
    uint32 line = 0;
    uint32 column = 0;
};

// 문장 하나의 시작이다(형식 25 — SparksDebugger 3절 DB-D4). 줄·열은 문장의 첫 글자다(첫 명령의
// 위치와 다를 수 있다 — 여러 줄 호출식은 첫 인자의 명령이 먼저 온다). breakpoint와 step이 멈추는
// 자리다.
struct BytecodeStatement {
    uint32 word = 0; // 문장이 낸 첫 명령의 모듈 단어 번호
    uint32 line = 0;
    uint32 column = 0;
};

inline constexpr uint8 BytecodeLocalParameter = 1 << 0; // 매개변수(this 포함)
inline constexpr uint8 BytecodeLocalFlagsMask = BytecodeLocalParameter;

// 지역 변수가 레지스터에 있는 구간 하나다(형식 25 — SparksDebugger 3절 DB-D5). 블록 배치가 원문
// 순서와 달라 변수 하나가 여러 항목일 수 있다. 구간 밖에서는 그 레지스터를 다른 값이 쓸 수 있다.
struct BytecodeLocal {
    uint32 function = 0;           // 함수 번호
    uint32 name = NoBytecodeIndex; // 문자열 번호
    uint32 type = NoBytecodeIndex; // 타입 표기의 문자열 번호
    uint32 firstAddress = 0;       // 값이 있는 함수 안 명령 주소 [firstAddress, endAddress)
    uint32 endAddress = 0;
    uint16 first = 0; // 첫 레지스터
    uint8 slots = 0;
    BytecodeBank bank = BytecodeBank::Scalar;
    uint8 flags = 0;
};

struct BytecodeSwitchCase {
    int64 value = 0;
    uint32 target = 0; // 함수 안 명령 주소
};

struct BytecodeSwitchTable {
    uint32 firstCase = 0;
    uint32 caseCount = 0;
    uint32 defaultTarget = 0;
};

// await 지점에서 살아 있는 레지스터 구간이다(재개 때 보존 — verifier·GC 경계).
struct BytecodeLiveRange {
    BytecodeBank bank = BytecodeBank::Scalar;
    uint16 first = 0;
    uint16 count = 0;
};

struct BytecodeAwaitPoint {
    uint32 address = 0; // AWAIT·AWAITEV 명령의 함수 안 주소
    uint32 firstLive = 0;
    uint32 liveCount = 0;
};

// TYPE 구역(형식 버전 2 — SparksBytecode 5절)의 타입 종류다.
enum class BytecodeTypeKind : uint8 {
    Struct,
    Enum
};

// CLAS 필드의 attribute bit다(형식 8 — SL 10.1절, 엔진 FieldFlags 대응은 host가 한다).
inline constexpr uint32 BytecodeFieldEdit = 1u << 0;
inline constexpr uint32 BytecodeFieldSave = 1u << 1;
inline constexpr uint32 BytecodeFieldNet = 1u << 2;
inline constexpr uint32 BytecodeFieldLet = 1u << 3;
// 소유 subobject 필드(`let Hinge = Hinge()` — manifest kind `subobject`, SparksBytecode 6.1절)다.
inline constexpr uint32 BytecodeFieldSubobject = 1u << 4;
// `@cvar` 필드(형식 19 — ScriptRuntime 21장 25.9절 d4-D2)다. 모듈 cvars 표에 항목이 하나 있다.
inline constexpr uint32 BytecodeFieldCVar = 1u << 5;
inline constexpr uint32 BytecodeFieldAttributes = BytecodeFieldEdit | BytecodeFieldSave |
                                                  BytecodeFieldNet | BytecodeFieldLet |
                                                  BytecodeFieldSubobject | BytecodeFieldCVar;

// 이 모듈이 참조하는 Sparks struct·enum의 배치다. struct 값 버퍼는 bank 묶음
// 순(Scalar·Ref·Buf)이다.
struct BytecodeType {
    uint32 name = NoBytecodeIndex; // Type 참조와 같은 표시 이름의 문자열 번호
    BytecodeTypeKind kind = BytecodeTypeKind::Struct;
    // 형식 12(ScriptRuntime 12절 EI2f8e1): 표지(BytecodeTypeDeclared — 이 모듈이 선언한 타입)와
    // manifest TypeId(발급 대기면 0).
    uint8 flags = 0;
    BytecodeStableId id{};
    // 형식 13(ScriptRuntime 12절 EI2f8e3b): Sparks struct의 기본값 함수(`<Struct>.$default` —
    // 매개변수 없이 멤버 초기값으로 만든 struct를 돌려준다, host 기본 이미지의 원천). enum·없음은
    // NoIndex.
    uint32 defaultFunction = NoBytecodeIndex;
    uint32 firstField = 0;
    uint32 fieldCount = 0;
    uint16 slots[BytecodeBankCount] = {}; // struct의 bank별 slot 수
};

// struct 필드(enum은 case) 하나다. offset은 struct 내용의 절대 slot 위치다(enum은 0).
struct BytecodeTypeField {
    uint32 name = NoBytecodeIndex;
    uint8 bank = 0;
    uint8 slots = 0;
    uint32 offset = 0;
    uint8 flags = 0; // CLASS 필드만(형식 v4): BytecodeFieldHeld
    // CLASS 필드(형식 v5 — SparksReload K4)·TYPE struct 멤버(형식 12 — ScriptRuntime 12절
    // EI2f8e1): 타입 표기(정규 표시 이름 — 다른 모듈 선언은 타입 인자까지 `<경로>:` 접두). enum
    // case는 NoIndex다. `@formerly` 옛 이름의 문자열 번호(없으면 NoIndex — CLASS 필드만)는 reload의
    // 필드 대응이 쓴다.
    uint32 type = NoBytecodeIndex;
    // CLASS 필드(형식 8 — ScriptRuntime SR-D3)·TYPE 필드(형식 12 — struct 멤버 FieldId, enum case
    // ID): manifest ID(발급 대기면 0)와 attribute bit(enum case는 0).
    BytecodeStableId id{};
    uint32 attributes = 0;
    // CLASS 필드(형식 9 — ScriptRuntime 10절)·TYPE struct 멤버(형식 12): 대상 TypeId(객체·enum·
    // struct·Soft·원소·Map 키 — 엔진 타입은 binding schema 타입 id, Sparks 타입은 manifest
    // TypeId). 대상이 없거나 발급 대기면 0.
    BytecodeStableId targetId{};
    // CLASS 필드·TYPE struct 멤버(형식 11 — ScriptRuntime 12절 EI2f8d2b1): Map 필드(`Map<K, V>` —
    // Buf 1 slot)의 값 V 대상 TypeId(객체 클래스·enum·struct, `Soft<A>`면 A — targetId는 키 K의
    // 대상이다). Map이 아니거나 대상이 없으면 0.
    BytecodeStableId valueTargetId{};
    uint32 formerName = NoBytecodeIndex;
    // CLASS 필드만(형식 v6 — SparksReload 5절): 형태 표기(타입 표기의 Sparks struct·enum 뒤에
    // `{…}`로 배치·case를 펼친 글자 — 펼칠 것이 없으면 타입 표기와 같은 번호). reload는 타입과
    // 형태가 모두 같아야 옛 값을 옮긴다.
    uint32 shape = NoBytecodeIndex;
};

// TYPE 표지다(형식 12 — ScriptRuntime 12절 EI2f8e1): 이 모듈이 선언한 타입(TYPE 표는 참조한 다른
// 모듈 타입도 싣는다 — host는 선언 표지가 있는 타입만 등록한다).
inline constexpr uint8 BytecodeTypeDeclared = 1;

// CLASS 필드 표지다(SparksRuntime 2.6절): 유지 자원 필드(Ref 1 slot — Disable·Detach가 해제).
inline constexpr uint8 BytecodeFieldHeld = 1;

// 수명·물리 hook 종류다(SL 5.1절 — 클래스당 종류마다 하나).
enum class BytecodeHookKind : uint8 {
    Awake,
    Enable,
    Start,
    Tick,
    FixedTick,
    LateTick,
    Disable,
    Destroy,
    TriggerEnter,
    TriggerExit,
    CollisionEnter,
    CollisionExit,
    Validate,
    Count
};

ROCKS_SPARKSVM_API const char* BytecodeHookKindName(BytecodeHookKind kind) noexcept;

// handler·물리 hook의 재진입 정책이다(SL 6.1절 — await가 있는 handler·물리 hook만 표시).
enum class BytecodeReentry : uint8 {
    None,
    SkipWhileBusy,
    Restart
};

// CLASS 구역(형식 버전 3 — Docs/Design/SparksRuntime.ko.md 2.1절)의 클래스 하나다. 범위는 이
// 클래스가 선언한 것만이다(기반 사슬은 session이 잇는다).
struct BytecodeClass {
    uint32 name = NoBytecodeIndex;
    uint32 baseClass = NoBytecodeIndex; // 같은 모듈 기반 클래스 번호(앞선 클래스)
    // 다른 모듈 Sparks 기반(`<경로>:Class`) 또는 엔진 기반 타입 이름의 문자열 번호.
    uint32 baseName = NoBytecodeIndex;
    uint32 firstField = 0; // classFields 범위(위치는 자기 bank 구역 안)
    uint32 fieldCount = 0;
    uint32 firstHook = 0;
    uint32 hookCount = 0;
    uint32 firstHandler = 0;
    uint32 handlerCount = 0;
    uint32 firstEvent = 0;
    uint32 eventCount = 0;
    uint16 slots[BytecodeBankCount] = {}; // 자기 필드의 bank별 slot 수
    uint32 initializer = NoBytecodeIndex; // `<Class>.$init` 함수 번호
    BytecodeStableId id{};                // TypeId(형식 8 — 발급 대기면 0)
    // 기반의 TypeId다(형식 9 — ScriptRuntime 10절): 엔진 기반은 binding schema 타입 id, Sparks
    // 기반은 그 클래스의 TypeId(발급 대기면 0). 기반이 없으면 0이다.
    BytecodeStableId baseId{};
    // 클래스 표지다(형식 17 — BytecodeClassService 등, ScriptRuntime 15장 19.3절 f2-D1).
    uint32 flags = 0;
    // 엔진 재정의·interface 구현 표의 범위다(형식 21 — BytecodeModule::classNatives, ScriptRuntime
    // 41장 33.8.2). 클래스 순서대로 빈틈없이 이어진다.
    uint32 firstNative = 0;
    uint32 nativeCount = 0;
    // 이 클래스가 base 목록에 처음 쓴 엔진 interface(조상 포함 — 엔진 사슬이 C++로 구현한
    // interface에서 멈춘다)의 범위다(형식 23 — BytecodeModule::classInterfaces, ScriptRuntime 45장
    // 33.11 e-D1). host가 타입의 구현 표에 ScriptImplemented 항목으로 싣는다. 클래스 순서대로
    // 빈틈없이 이어진다.
    uint32 firstInterface = 0;
    uint32 interfaceCount = 0;
};

// 엔진 재정의·interface 구현 항목의 종류다(형식 21).
enum class BytecodeClassNativeKind : uint8 {
    Override,  // 엔진 재정의 가능 함수(IR-D14 재정의 포함)를 Sparks 메서드가 재정의한다
    Interface, // 엔진 interface 함수를 Sparks 메서드가 구현한다
    Count
};

ROCKS_SPARKSVM_API const char* BytecodeClassNativeKindName(BytecodeClassNativeKind kind) noexcept;

// 클래스의 엔진 재정의·interface 구현 항목 하나다(형식 21 — ScriptRuntime 41장 33.8.2). host가
// C++ 가상 호출·interface 호출을 Sparks 함수로 잇는 표다(VM은 쓰지 않는다).
// - owner: Override는 엔진 함수를 싣는 schema 타입의 TypeId(IR-D14는 구현 클래스), Interface는
//   함수를 선언한 interface TypeId다.
// - function: 엔진 FunctionId(IR-D14 재정의·interface 구현은 interface 함수 ID)다.
// - body: 이 모듈 함수 표 번호(그 클래스의 메서드)다. Interface 항목의 NoBytecodeIndex는 구현을
//   Sparks 기반 클래스에서 물려받았다는 뜻이고 host가 등록 때 기반 사슬에서 같은 이름으로 잇는다.
// - descriptor: 컴파일한 엔진 함수 서술자(NativeFunction 참조와 같은 문법 — 수신자 `x` 먼저)의
//   문자열 번호이고 host가 지금 엔진 시그니처와 글자로 대조한다(Override는 형식 22 — ScriptRuntime
//   44장 33.10.2 d-D3a, Interface는 형식 23 — 45장 33.11 e-D1, interface 함수의 서술자).
// - member: Interface는 구현 메서드의 Sparks 이름(binding schema 함수 이름)의 문자열 번호다(형식
//   23 — host가 NoBytecodeIndex body를 기반 사슬에서 이 이름으로 잇는다). Override는
//   NoBytecodeIndex다(메서드 이름은 body 이름에서 나온다).
struct BytecodeClassNative {
    BytecodeClassNativeKind kind = BytecodeClassNativeKind::Override;
    BytecodeStableId owner{};
    BytecodeStableId function{};
    uint32 body = NoBytecodeIndex;
    uint32 descriptor = NoBytecodeIndex;
    uint32 member = NoBytecodeIndex;
};

// CLASS 클래스 표지 비트다(형식 17). 패키지 manifest `services`가 가리킨 `WorldService` 파생
// 클래스다 — host가 World마다 instance 하나를 만든다(ScriptRuntime 15장 19.3절).
inline constexpr uint32 BytecodeClassService = 1;
inline constexpr uint32 BytecodeClassFlagsMask = BytecodeClassService;

// `@tick` Phase 값이다(형식 14 — 엔진 OnTick 단계와 같은 셋, `on Tick`만).
enum class BytecodeTickPhase : uint8 {
    PrePhysics,
    PostPhysics,
    PreRender,
    Count
};

ROCKS_SPARKSVM_API const char* BytecodeTickPhaseName(BytecodeTickPhase phase) noexcept;

// hook 항목의 `@tick` 표지 비트다(형식 14 — 쓴 인자). Tick 계열 hook만 가질 수 있고 Phase는 Tick만
// 가진다(ScriptRuntime 11장 14절 EI3b1d).
inline constexpr uint8 BytecodeTickPhaseSet = 1u << 0;
inline constexpr uint8 BytecodeTickIntervalSet = 1u << 1;
inline constexpr uint8 BytecodeTickPrioritySet = 1u << 2;
inline constexpr uint8 BytecodeTickFlagsMask =
    BytecodeTickPhaseSet | BytecodeTickIntervalSet | BytecodeTickPrioritySet;

// 클래스 hook 하나다. tick* 칸은 `@tick` 인자(형식 14)이고 표지가 없는 칸은 0이다.
struct BytecodeHook {
    BytecodeHookKind kind = BytecodeHookKind::Awake;
    uint32 function = NoBytecodeIndex;
    uint8 tickFlags = 0;
    BytecodeTickPhase tickPhase = BytecodeTickPhase::PrePhysics;
    double tickInterval = 0.0; // 초(유한한 0 이상)
    int32 tickPriority = 0;
    // 재진입 정책(형식 18): Trigger·Collision hook이면서 await가 있는 함수만 None이 아니다.
    BytecodeReentry reentry = BytecodeReentry::None;
};

// 표준 복제 컨테이너 필드의 원소 이벤트다(형식 28 — ScriptRuntime 56장 7b-D21·D32). handler의
// 마지막 경로 마디가 그 필드다.
enum class BytecodeElementEvent : uint8 {
    None, // 이벤트나 필드 전체의 Changed
    Removed,
    Added,
    Changed, // NetSet에는 없다(값이 곧 ID다)
    Reset,   // 원소 이벤트를 내지 못했다: 목록을 처음부터 다시 읽는다
    Count
};

// 언어의 이벤트 이름이다(`ItemRemoved`·`ItemAdded`·`ItemChanged`·`Reset`). None은 빈 글자다.
ROCKS_SPARKSVM_API const char* BytecodeElementEventName(BytecodeElementEvent event) noexcept;

// 필드 타입 표기가 뜻하는 표준 복제 컨테이너다(SL 14.5절).
enum class BytecodeNetContainer : uint8 {
    None,
    Array,
    List,
    Map,
    Set
};

// 필드 타입 표기(`NetArray<int>`)의 종류다. 다른 타입은 None이다.
//   if (BytecodeNetContainerOf(module.String(field.type)) != BytecodeNetContainer::None) { ... }
ROCKS_SPARKSVM_API BytecodeNetContainer BytecodeNetContainerOf(StringView type) noexcept;

// 타입 표기 type의 필드에 event가 있는지다: 표준 복제 컨테이너만, NetSet은 Changed가 없다.
ROCKS_SPARKSVM_API bool BytecodeHasElementEvent(StringView type,
                                                BytecodeElementEvent event) noexcept;

// 표준 복제 컨테이너가 `MaxCount:`를 생략했을 때의 원소 수 상한이다(엔진 NetSchema와 같다).
inline constexpr uint32 BytecodeNetContainerDefaultCount = 1024;

struct BytecodeHandler {
    uint32 path = NoBytecodeIndex;  // 경로 글자(빈 글자는 자기 이벤트 — 표시용)
    uint32 event = NoBytecodeIndex; // 이벤트 이름(표시용)
    uint32 function = NoBytecodeIndex;
    BytecodeReentry reentry = BytecodeReentry::None;
    uint8 awaits = 0;
    // 경로 참조(handlerPaths 범위 — 마디마다 Field·Context 참조, SparksRuntime 2.3절 R7). Changed는
    // 마지막 마디가 감시 필드다.
    uint32 firstPath = 0;
    uint32 pathCount = 0;
    // 이벤트 참조(Event — Changed·원소 이벤트와 풀지 못한 경로는 NoBytecodeIndex).
    uint32 eventRef = NoBytecodeIndex;
    // 형식 28: None이 아니면 event가 그 이름이고 eventRef는 비었다.
    BytecodeElementEvent element = BytecodeElementEvent::None;
};

struct BytecodeEvent {
    uint32 name = NoBytecodeIndex;
    uint32 arguments = NoBytecodeIndex; // 인자 서술자(피연산자 부분), 인자가 없으면 NoIndex
    // 형식 15: 엔진 이벤트 필드로 노출할 때의 FieldId(manifest — 발급 대기면 0).
    BytecodeStableId id{};
    // 형식 16: 매개변수 이름(`,`로 이은 문자열 번호 — 버린 매개변수는 `_`, 인자가 없으면 NoIndex).
    // 엔진 이벤트 필드 schema의 매개변수 이름이다(ScriptRuntime 13장 d2c1).
    uint32 parameters = NoBytecodeIndex;
};

// `@cvar` 필드의 값 종류다(형식 19 — 필드 타입 `bool`·`int`·`float`·`string`).
enum class BytecodeCVarKind : uint8 {
    Bool,
    Int,
    Float,
    String,
    Count
};

ROCKS_SPARKSVM_API const char* BytecodeCVarKindName(BytecodeCVarKind kind) noexcept;

// `@cvar` 범위 표지 비트다(형식 19 — 쓴 인자, 숫자 종류만).
inline constexpr uint8 BytecodeCVarMinSet = 1u << 0;
inline constexpr uint8 BytecodeCVarMaxSet = 1u << 1;
inline constexpr uint8 BytecodeCVarRangeMask = BytecodeCVarMinSet | BytecodeCVarMaxSet;

// 스크립트 정의 CVar 하나다(형식 19 — ScriptRuntime 21장 25.9절 d4-D2, CLAS 구역 끝). host가
// 링크 전에 설정 문맥에 등록하고 필드를 World 범위 값의 거울로 쓴다.
struct BytecodeCVar {
    uint32 classIndex = NoBytecodeIndex; // 필드를 선언한 클래스(classes 번호)
    uint32 field = NoBytecodeIndex;      // classFields 번호(그 클래스의 범위 안, BytecodeFieldCVar)
    uint32 name = NoBytecodeIndex;       // CVar 이름(문자열 번호)
    uint32 help = NoBytecodeIndex;       // 도움말(문자열 번호, 비지 않는다)
    BytecodeCVarKind kind = BytecodeCVarKind::Bool;
    uint8 rangeFlags = 0; // BytecodeCVar*Set
    double min = 0.0;     // 표지가 없으면 0
    double max = 0.0;
    // 기본값(필드 초기값): Bool 0·1, Int int64 bit, Float double bit, String 문자열 번호.
    uint64 defaultValue = 0;
};

// `@edit` 범위 항목이 가리키는 필드 표다(형식 20 — ScriptRuntime 35장 32.107절 f3b-D1).
enum class BytecodeEditOwner : uint8 {
    ClassField,   // classFields 번호
    StructMember, // typeFields 번호(이 모듈이 선언한 struct의 멤버)
    Count
};

// `@edit` 범위 값의 종류다(형식 20 — 필드 타입: 부호 있는 정수 Int, 부호 없는 정수 UInt, 실수
// Float).
enum class BytecodeEditNumberKind : uint8 {
    Int,   // int64 bit
    UInt,  // uint64
    Float, // double bit
    Count
};

ROCKS_SPARKSVM_API const char* BytecodeEditNumberKindName(BytecodeEditNumberKind kind) noexcept;

// `@edit` 범위 표지 비트다(형식 20 — 쓴 인자, 하나 이상).
inline constexpr uint8 BytecodeEditMinSet = 1u << 0;
inline constexpr uint8 BytecodeEditMaxSet = 1u << 1;
inline constexpr uint8 BytecodeEditRangeMask = BytecodeEditMinSet | BytecodeEditMaxSet;

// float32 최근접 짝수 반올림이 무한대가 되는 절댓값(2^128 - 2^103)이다. 이보다 작은 유한 값은
// float32로 반올림해도 유한하다 — 언어의 float32 상수 변환, `@edit` 범위 검사, verifier가 같은
// 한계를 쓴다.
inline constexpr double Float32RoundingLimit = 340282356779733661637539395458142568448.0;

// `@edit(Min:, Max:)` 필드 하나의 편집 범위다(형식 20 — ScriptRuntime 35장 32.107절 f3b-D1, CLAS
// 구역 끝). 편집기 Inspector의 값 범위로 host가 등록 편집 블록에 옮긴다. 범위를 쓴 `@edit` 필드마다
// 하나, owner(ClassField 먼저) 다음 field 번호 오름차순이다. 표지 없는 칸은 0이다. kind는 필드 타입
// 표기(int8–int64·int → Int, uint8–uint64 → UInt, float32·float64·float → Float)와 같고 값은 그
// 타입에 든다(정수는 비트 폭, float32는 Float32RoundingLimit 미만의 크기 — f3b-D1 개정).
struct BytecodeEditRange {
    BytecodeEditOwner owner = BytecodeEditOwner::ClassField;
    BytecodeEditNumberKind kind = BytecodeEditNumberKind::Int;
    uint8 flags = 0; // BytecodeEdit*Set
    uint32 field = NoBytecodeIndex;
    uint64 min = 0;
    uint64 max = 0;
};

// `@editorButton` 함수 하나다(형식 26 — ScriptRuntime 55장 55.4절 13b-D3, CLAS 구역 끝). 편집기
// 세부 패널이 버튼으로 보인다. 에디터 데이터가 있는 host만 읽는다. 클래스 번호, 함수 번호 순이다.
struct BytecodeEditorButton {
    uint32 classIndex = NoBytecodeIndex; // 함수를 선언한 클래스(classes 번호)
    // 그 클래스의 메서드다(functions 번호). 매개변수는 this뿐이고, 돌려주는 값이 없거나
    // `Result<void>`다(Scalar 1 slot).
    uint32 function = NoBytecodeIndex;
    BytecodeStableId id{}; // FunctionId(발급 대기면 0)
};

// 복제 필드가 가는 연결이다(형식 27 — 엔진 NetFieldCondition과 같은 순서).
enum class BytecodeNetCondition : uint8 {
    None,
    OwnerOnly,
    SkipOwner,
    InitialOnly,
    Count
};

ROCKS_SPARKSVM_API const char* BytecodeNetConditionName(BytecodeNetCondition condition) noexcept;

// 복제 필드 표지 비트다(형식 27).
inline constexpr uint8 BytecodeNetPredicted = 1u << 0;
inline constexpr uint8 BytecodeNetRange = 1u << 1; // rangeKind·min·max를 썼다
inline constexpr uint8 BytecodeNetFlagMask = BytecodeNetPredicted | BytecodeNetRange;

// `MaxCount:`·`MaxElementBytes:`의 상한이다(엔진 NetMaxElementCount와 같다).
inline constexpr uint32 BytecodeNetMaxCount = 65'535;

// 실수 범위를 정밀도로 나눈 칸 수다. 나누어떨어지는 범위가 계산 오차로 한 칸 늘지 않게, 정수에
// 오차만큼 가까우면 그 정수다. 엔진 NetFixedRange와 같은 식이고 SparksNetLimitTests가 대조한다.
// BytecodeNetRangeFits가 참인 값만 받는다.
ROCKS_SPARKSVM_API uint64 BytecodeNetRangeSteps(double minimum, double maximum,
                                                double precision) noexcept;

// 엔진이 받는 실수 범위인지다: 모두 유한하고 minimum < maximum, precision > 0, 칸 수는 2^32 -
// 1까지.
ROCKS_SPARKSVM_API bool BytecodeNetRangeFits(double minimum, double maximum,
                                             double precision) noexcept;

// `@net` 필드 하나의 지정자다(형식 27 — ScriptRuntime 56장 7b-D5·D10, CLAS 구역 끝). host가 엔진의
// FieldNetMeta로 옮긴다. `@net` 클래스 필드와 이 모듈이 선언한 struct의 `@net` 멤버마다 하나씩
// 있고, owner(ClassField 먼저) 다음 field 번호 오름차순이다. 쓰지 않은 칸은 기본값이다. struct
// 멤버는 값을 줄이는 칸(범위·정밀도·상한)만 쓴다.
struct BytecodeNetField {
    BytecodeEditOwner owner = BytecodeEditOwner::ClassField;
    BytecodeNetCondition condition = BytecodeNetCondition::None;
    uint8 flags = 0; // BytecodeNet* 표지
    BytecodeEditNumberKind rangeKind = BytecodeEditNumberKind::Int;
    uint32 field = NoBytecodeIndex;
    uint32 group = NoBytecodeIndex; // 그룹 이름의 문자열 번호
    // 범위의 두 끝이다(BytecodeEditRange와 같은 표현).
    uint64 min = 0;
    uint64 max = 0;
    double precision = 0.0;
    uint32 maxCount = 0;
    uint32 maxElementBytes = 0;
};

// RPC 본문이 도는 곳이다(형식 29 — 엔진 RpcTarget과 같은 순서).
enum class BytecodeRpcTarget : uint8 {
    Server,
    AllClients,
    OwnerClient,
    Count
};

ROCKS_SPARKSVM_API const char* BytecodeRpcTargetName(BytecodeRpcTarget target) noexcept;

// RPC 표지 비트다(형식 29).
inline constexpr uint8 BytecodeRpcReliable = 1u << 0;
inline constexpr uint8 BytecodeRpcSkipOwner = 1u << 1; // AllClients만
inline constexpr uint8 BytecodeRpcOverride = 1u << 2;  // 기반 클래스의 RPC를 재정의했다
inline constexpr uint8 BytecodeRpcFlagMask =
    BytecodeRpcReliable | BytecodeRpcSkipOwner | BytecodeRpcOverride;

// bank 하나의 frame slot 수 상한이다(레지스터 번호가 8 bit다).
inline constexpr uint32 BytecodeFrameSlots = 256;

// `@rpc` 메서드 하나다(형식 29 — ScriptRuntime 58장 rp-D11, CLAS 구역 끝). 이 모듈의 클래스가
// 선언하거나 재정의한 것마다 하나씩이고 클래스 번호, 함수 번호 순이다. 재정의한 것은 원래 선언의
// 값을 그대로 갖는다. 쓰지 않은 칸은 기본값이다.
struct BytecodeRpc {
    uint32 classIndex = NoBytecodeIndex;
    uint32 function = NoBytecodeIndex; // 그 클래스의 메서드(functions 번호)다. 돌려주는 값이 없다
    BytecodeRpcTarget target = BytecodeRpcTarget::Server;
    uint8 flags = 0; // BytecodeRpc* 표지
    uint32 burst = 0;
    double rateLimit = 0.0;             // 초당 횟수(0은 기본값)
    uint32 validator = NoBytecodeIndex; // 검증 함수의 메서드 이름(문자열 번호)
    // 매개변수의 형태 표기를 `, `로 이은 글이다(문자열 번호). 앞 revision이 부른 값을 읽을 수
    // 있는지 가른다.
    uint32 signature = NoBytecodeIndex;
    // null이면 안 되는 객체 매개변수의 bit다(this 제외 Ref slot 순).
    uint64 requiredRefs[BytecodeFrameSlots / 64] = {};
};

struct BytecodeFunction {
    uint32 name = NoBytecodeIndex; // 표시 이름의 문자열 번호
    uint32 firstWord = 0;
    uint32 wordCount = 0;
    // bank마다 할당한 레지스터 수(= 호출 창 base)와 frame 크기(할당 수 + 가장 큰 창, 256 이하).
    uint16 registers[BytecodeBankCount] = {};
    uint16 frame[BytecodeBankCount] = {};
    // bank마다 매개변수 slot 수(this 포함 — 0번부터). struct 메서드의 this는 Buf 0번이다.
    uint16 parameters[BytecodeBankCount] = {};
    // 반환 값의 bank와 slot 수(값 없음은 slot 0). RETERR가 이 모양의 Result를 만든다.
    uint8 returnBank = 0;
    uint8 returnSlots = 0;
    // 본문 hash(위치 주석을 뺀 IR 덤프의 SHA-256 — 재컴파일 범위, SparksBytecode 6.2절).
    uint8 bodyHash[BytecodeHashBytes] = {};
    uint32 firstSwitch = 0;
    uint32 switchCount = 0;
    uint32 firstAwait = 0;
    uint32 awaitCount = 0;
    // 유지 자원 지역의 Ref 구간(형식 v4 — SparksRuntime 2.6절 R18): 언제나 0이거나 유지 자원
    // handle이다. 매개변수 뒤·할당 수 안.
    uint16 heldFirst = 0;
    uint16 heldCount = 0;
    // 선언의 첫 줄과 끝 줄이다(형식 25 — SparksDebugger 4.2절). `$init`은 class 선언의 범위이고,
    // 원문에 문장이 없는 `$default`는 0이다.
    uint32 firstLine = 0;
    uint32 lastLine = 0;
};

class BytecodeModule final {
public:
    explicit BytecodeModule(Allocator& allocator) noexcept
        : scalars(allocator), stringBytes(allocator), stringOffsets(allocator),
          stringLengths(allocator), refs(allocator), types(allocator), typeFields(allocator),
          classes(allocator), classFields(allocator), hooks(allocator), handlers(allocator),
          handlerPaths(allocator), events(allocator), functions(allocator), words(allocator),
          locations(allocator), switches(allocator), cases(allocator), awaits(allocator),
          liveRanges(allocator), cvars(allocator), editRanges(allocator), classNatives(allocator),
          classInterfaces(allocator), editorButtons(allocator), netFields(allocator),
          rpcs(allocator), statements(allocator), locals(allocator) {
    }

    BytecodeModule(BytecodeModule&&) noexcept = default;
    BytecodeModule& operator=(BytecodeModule&&) noexcept = default;

    StringView String(uint32 index) const noexcept {
        return StringView(stringBytes.Data() + stringOffsets[index], stringLengths[index]);
    }

    // 머리(`.sparkc` 5절): compiler version·모듈 import 경로(문자열 번호), 원문 content hash, 공개
    // 선언의 interface hash(LC4d 전에는 0), manifest profile(0 core, 1 full).
    uint32 compiler = NoBytecodeIndex;
    uint32 path = NoBytecodeIndex;
    uint8 contentHash[BytecodeHashBytes] = {};
    uint8 interfaceHash[BytecodeHashBytes] = {};
    uint8 profile = 0;

    Array<uint64> scalars;   // Scalar 상수(정수·double 비트·이름 id)
    Array<char> stringBytes; // 문자열 표(escape를 푼 UTF-8)
    Array<uint32> stringOffsets;
    Array<uint32> stringLengths;
    Array<BytecodeRef> refs;
    // TYPE 구역(형식 버전 2): Type 참조의 보조 번호가 types 번호, StructField 참조의 보조 번호가
    // typeFields 번호다.
    Array<BytecodeType> types;
    Array<BytecodeTypeField> typeFields;
    // CLASS 구역(형식 버전 3): 클래스 필드의 위치는 자기 bank 구역 안이다.
    Array<BytecodeClass> classes;
    Array<BytecodeTypeField> classFields;
    Array<BytecodeHook> hooks;
    Array<BytecodeHandler> handlers;
    Array<uint32> handlerPaths; // handler 경로 마디의 참조 번호
    Array<BytecodeEvent> events;
    Array<BytecodeFunction> functions;
    Array<uint32> words;               // 모든 함수의 명령 단어(함수는 구간)
    Array<BytecodeLocation> locations; // words와 같은 번호
    Array<BytecodeSwitchTable> switches;
    Array<BytecodeSwitchCase> cases;
    Array<BytecodeAwaitPoint> awaits;
    Array<BytecodeLiveRange> liveRanges;
    // 형식 19: `@cvar` 필드 표(CLAS 구역 끝 — 클래스·필드 순).
    Array<BytecodeCVar> cvars;
    // 형식 20: `@edit` 범위 표(CLAS 구역 끝 cvars 뒤 — owner·필드 순).
    Array<BytecodeEditRange> editRanges;
    // 형식 21: 엔진 재정의·interface 구현 표(CLAS 구역 끝 editRanges 뒤 — 클래스 순).
    Array<BytecodeClassNative> classNatives;
    // 형식 23: 클래스가 처음 쓴 엔진 interface의 TypeId 표(CLAS 구역 끝 classNatives 뒤 — 클래스
    // 순).
    Array<BytecodeStableId> classInterfaces;
    // 형식 26: `@editorButton` 함수 표(CLAS 구역 끝 classInterfaces 뒤 — 클래스·함수 순).
    Array<BytecodeEditorButton> editorButtons;
    // 형식 27: 복제 필드 표(CLAS 구역 끝 editorButtons 뒤).
    Array<BytecodeNetField> netFields;
    // 형식 29: RPC 표(CLAS 구역 끝 netFields 뒤).
    Array<BytecodeRpc> rpcs;
    // 형식 25: 디버거 표(DBUG 구역 끝). 문장은 단어 번호 순(단어마다 하나까지), 지역 변수는
    // 함수·시작 주소·bank·레지스터 순이다.
    Array<BytecodeStatement> statements;
    Array<BytecodeLocal> locals;
};

// 모듈의 bytecode 덤프(Docs/Design/SparksBytecode.ko.md 4.6절 `.bc`)를 out에 붙인다:
// 상수·문자열·참조 표, 함수마다 머리 줄(bank별 할당 수/frame 크기, 매개변수 slot 수)·await
// 지점·switch 표·명령(주소, opcode 이름, 피연산자, 원문 위치). 결정적이다. 실패: out의 할당 실패는
// 그 오류.
ROCKS_SPARKSVM_API Result<void> AppendBytecodeDump(StringBuilderBase& out,
                                                   const BytecodeModule& module) noexcept;

} // namespace rocks::sparks
