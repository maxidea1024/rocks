#pragma once

#include <Base/NumericLimits.h>
#include <Object/ObjectAccessContext.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/String.h>
#include <Meta/PropertyPathSchema.h>
#include <Meta/TypeSchema.h>
#include <Object/DetachedPath.h>
#include <Object/ObjectHandle.h>
#include <Object/RpcSend.h>
#include <Object/TypeLease.h>
#include <ScriptRuntime/ScriptAccess.h>
#include <SparksVm/VmHost.h>

namespace rocks {

class ConstructionContext;
class FunctionCall;
class Text;
class ObjectRegistry;
class PathTarget;
struct FieldValue;
struct PathStep;
struct RuntimeEventOps;
struct RuntimeFunctionOps;

namespace script_math {

struct MathMirror;

} // namespace script_math

namespace sparks {

struct VmSyncResult;

} // namespace sparks

namespace tags {

class TagDictionary;

} // namespace tags

// Sparks 문맥 이름의 종류다(ScriptRuntime 19.1절 f1-D1). World와 Input(20장 24.13절
// c4b-D1)이다(Session은 EI5, Caller는 네트워크 단계, Time은 문맥 객체가 없다). host의 Context
// 묶기가 참조 이름으로 종류를 찾고, 종류마다 문맥 객체를 하나 둔다(ScriptHost::SetContext).
enum class ScriptContextKind : uint8 {
    World,
    Input,
    Count
};

// host 정의 이벤트 인자의 종류다(Docs/Design/ScriptRuntime/15-EI3f.ko.md 19.14절 f3e-D1): 객체는
// Ref(서술자 `x` — 죽은 객체는 null로 넘긴다), 엔진 struct 값은 Buf(`st`)다.
enum class ScriptHostEventArgument : uint8 {
    Object,
    Struct
};

// host 정의 이벤트의 인자 하나다. type은 객체면 그 클래스(기록용), struct면 엔진 struct TypeId다.
struct ScriptHostEventParameter {
    ScriptHostEventArgument kind = ScriptHostEventArgument::Object;
    TypeId type{};
};

// C++ Event 필드 없이 host가 정의하는 엔진 이벤트다(15장 19.14절 f3e-D1 — 엔진 Actor 물리 이벤트
// `TriggerEntered` 등). 링크는 엔진 Event 참조의 (주인, 안정 ID)가 같으면 reflection 필드 대신 이
// 정의로 묶는다. owner는 이벤트를 선언한 엔진 클래스, id는 schema `events`의 ID, name은 로그용
// 이름, parameters는 인자다(struct 인자는 하나까지).
//   const ScriptHostEventParameter trigger[] = {{ScriptHostEventArgument::Object, actorType},
//                                               {ScriptHostEventArgument::Object, primitiveType}};
//   auto made = runtime.DefineHostEvent({actorType, triggerEnteredId, "TriggerEntered", trigger});
struct ScriptHostEventDesc {
    TypeId owner{};
    Guid id{};
    StringView name;
    Span<const ScriptHostEventParameter> parameters;
};

// VM 이름 계열 Scalar(`Tag`·`Row`·`Class`) 값의 Tag 범위
// 시작이다(Docs/Design/ScriptRuntime/18-EI5a.ko.md 22절 a-D1): Tag 값 = ScriptTagNumberBase +
// TagId, 0은 없음, [1, 2^32)는 Row·Class 이름(EI5g) 자리다. 번호는 runtime에 묶인 태그 사전
// 안에서만 뜻이 있다.
inline constexpr uint64 ScriptTagNumberBase = uint64(1) << 32;

// 최상위 `Class<T>?` 값(엔진 ClassRef 필드·인자·반환·엔진 struct 멤버, Sparks `Class<T>?`)의 VM
// Scalar 칸 수다: [있음, 이름 번호](Docs/Design/ScriptRuntime/23-EI5g.ko.md 27.9절 g4c1-D3).
// 원소 `Class<T>`는 이름 번호 하나다.
inline constexpr uint32 ScriptOptionalClassSlots = 2;

// Sparks `Soft<T>` 값의 VM Scalar 칸 수다: [AssetLo, AssetHi](빈 값이 없다 — SL SD19). 최상위 엔진
// 소프트 참조·Sparks `Soft<T>?`는 [있음, AssetLo, AssetHi]다(Docs/Design/ScriptRuntime/
// 25-EI4-Plan.ko.md 29.30절 c3-D2).
inline constexpr uint32 ScriptSoftSlots = 2;
inline constexpr uint32 ScriptOptionalSoftSlots = 3;

// 객체가 아닌 실행 중 값(host 값)의 VM Ref 배치다(Docs/Design/ScriptRuntime/20-EI5c.ko.md 24.5절
// c2-D1): ScriptHostValueBit | 종류 << ScriptHostValueKindShift | 번호. 객체 handle(slot << 32 |
// generation, slot < ClusterSlotLimit)은 bit 63에 닿지 않아 두 공간이 겹치지 않는다. 같은 값은 같은
// bit다(VM `==`·Changed가 bit로 비교한다).
inline constexpr uint64 ScriptHostValueBit = uint64(1) << 63;
inline constexpr uint32 ScriptHostValueKindShift = 48;
inline constexpr uint64 ScriptHostValueKindMask = 0xff;
inline constexpr uint64 ScriptHostValueIndexMask = (uint64(1) << ScriptHostValueKindShift) - 1;

// host 값의 종류다(c2-D1 — 번호는 고정이라 같은 값이 실행마다 같다). InputAction은 액션 이름 사전
// 번호(20장), CVar는 `cvar::Index` 값(21장 d-D2 — Sparks `CVarRef<T>`)이다. Asset은 로드한 에셋
// 값(에셋 테이블 칸 — 25장 29.5절 a1-D3), LoadRequest는 로드 요청 handle(유지 자원)이다.
// InputContextHold는 `Input.StartContext`가 얻은 입력 context(유지 자원 — 20장 24.13절 c4b-D2)다.
// SaveRequest는 `Saves` 함수가 돌려주는 저장 요청 handle(유지 자원 — SaveGame 8절)이다.
// StreamingRequest는 `Actor.Teleport`·`World.LayerReady`·`StreamingHold.Ready`가 돌려주는 요청
// handle, StreamingHold는 `World.Prefetch`가 돌려주는 미리 읽기 handle이다(둘 다 유지 자원 —
// 52장).
// AudioLoop은 `World.Audio.StartLoop`이 얻은 loop 재생(유지 자원 `LoopHandle` — 26장 30.1절
// f-D5)다.
// RenderTarget은 `World.Rendering`이 만들거나 연 render target의 사용자, DynamicMaterial은 그가
// 만든 머티리얼의 사용자다(둘 다 유지 자원 — RenderTargetTexture 13장).
enum class ScriptHostValueKind : uint8 {
    None,
    InputAction,
    CVar,
    Asset,
    LoadRequest,
    InputContextHold,
    AudioLoop,
    SaveRequest,
    StreamingRequest,
    StreamingHold,
    RenderTarget,
    DynamicMaterial,
    Count
};

// kind·index의 host 값이다. kind가 None·Count 밖이거나 index가 ScriptHostValueIndexMask를 넘으면
// Fatal이다(공급자 버그 — 스크립트 입력으로는 생기지 않는다).
//   call.Refs()[0] = MakeScriptHostValue(ScriptHostValueKind::InputAction, index);
ROCKS_SCRIPTRUNTIME_API uint64 MakeScriptHostValue(ScriptHostValueKind kind, uint64 index) noexcept;

constexpr bool IsScriptHostValue(uint64 value) noexcept {
    return (value & ScriptHostValueBit) != 0;
}

// host 값의 종류다(host 값이 아니면 None).
constexpr ScriptHostValueKind ScriptHostValueKindOf(uint64 value) noexcept {
    if (!IsScriptHostValue(value)) {
        return ScriptHostValueKind::None;
    }

    const uint64 kind = (value >> ScriptHostValueKindShift) & ScriptHostValueKindMask;
    return kind < static_cast<uint64>(ScriptHostValueKind::Count)
               ? static_cast<ScriptHostValueKind>(kind)
               : ScriptHostValueKind::None;
}

constexpr uint64 ScriptHostValueIndexOf(uint64 value) noexcept {
    return value & ScriptHostValueIndexMask;
}

// host 값 종류의 생존 질의다(c2-D2): index가 아직 뜻이 있는지(액션은 사전 안 번호).
using ScriptHostValueQuery = bool (*)(void* context, uint64 index) noexcept;

// host 값 종류의 선택 연산이다(모두 null이면 없음 — 25장 29.5절 a1-D4).
// - toId·fromId: 엔진 id 변환(23장 27.13절 g5-D2 — 스크립트 필드의 엔진 칸이 id인 종류:
// InputAction은
//   Guid 칸, Asset은 소프트 참조 칸 — 25장 29.7절 a2-D2). toId는 VM 번호 → 엔진 id(모르는 번호면
//   거짓)이고 부작용이 없다. fromId는 엔진 id → VM 번호(받지 못하면 거짓 — 종류가 원인을 로그로
//   남긴다)이고, target은 그 자리의 대상 타입이다(Asset은 대표 에셋 타입을 대조한다, 대상이 없는
//   자리는 빈 TypeId). fromId는 그 id의 VM 값을 만들 수 있다(Asset은 상주 에셋의 에셋 테이블 칸 —
//   a2-D4, 편집 모드 bridge는 상주를 요구하지 않는다 — 51장 ea-D3). 둘이 함께 있어야 한다.
// - release: 유지 자원 host 값의 해제다(VmHost::ReleaseHeld 계약 — 사용자 코드·할당·실패 없음,
//   이미 놓은 번호도 받는다).
// - watchLoad: 로드 요청 host 값의 조회다(VmHost::WatchLoad 계약 — 조회만, take면 결과를 꺼낸다).
// - progress: 로드 요청 host 값의 진행률(0–1)이다(`LoadRequest.Progress`). 없는 번호면 거짓이다.
//   요청 종류(watchLoad가 있는 종류)는 함께 채운다.
// - claimsType: 대상 타입 type의 값을 이 종류가 맡는지다(Asset 종류는 `rocks::Asset` 파생 — 그
//   타입의 Sparks 필드 등록이 이것을 본다, a1-D8). 부작용 없는 조회다.
//
// 사용 예:
//   ScriptHostValueOps ops;
//   ops.toId = &ActionIdOf;     // 사전 IdOf
//   ops.fromId = &ActionOfId;   // 사전 FindById
//   (void)runtime.RegisterHostValueKind(ScriptHostValueKind::InputAction, &IsKnownAction,
//                                       bridge, ops);
struct ScriptHostValueOps {
    bool (*toId)(void* context, uint64 index, Guid& out) noexcept = nullptr;
    bool (*fromId)(void* context, const Guid& id, TypeId target, uint64& index) noexcept = nullptr;
    void (*release)(void* context, uint64 index) noexcept = nullptr;
    sparks::VmHost::LoadState (*watchLoad)(void* context, uint64 index, bool take,
                                           sparks::VmLoadOutcome& out) noexcept = nullptr;
    bool (*progress)(void* context, uint64 index, double& out) noexcept = nullptr;
    bool (*claimsType)(void* context, TypeId type) noexcept = nullptr;
};

// 검증 리터럴 하나의 묶기 요청이다(22절 a-D4). type은 결과 타입 이름(`Tag`·`Soft<DataAsset>`),
// text는 글자(`Tag("A.B")`의 `A.B`), namedArguments는 이름 지정 인자 테이블(`이름=bank글자;…` —
// 없으면 빈 글자)다. 글자는 묶는 동안만 유효하다.
struct ScriptLiteralRequest {
    StringView type;
    StringView text;
    StringView namedArguments;
    // `Asset(...)` 리터럴의 대상 에셋 타입이다(`Soft<T>`·하드 `T`의 T — 25장 29.16절 a3c2-D2,
    // 그 밖의 리터럴과 schema에 ID가 없는 타입은 0).
    TypeId target;
};

// 묶은 리터럴이다: 공급자가 정한 값 번호(make에 그대로 준다)와 VM 값 배치(bank·slot 수 — Ref·Buf는
// 1 slot)다.
struct ScriptLiteralValue {
    uint64 value = 0;
    uint8 bank = 0;
    uint8 slots = 0;
};

// 리터럴 공급자 함수다. bind는 링크 때 불리고 못 묶으면 오류와 reason(영어 한 줄)이다. make는
// NEWLIT마다 값 번호로 결과 창 0번에 값을 만든다 — 부작용 없는 결정적 생성이어야 한다(초기값
// 캡처가 부른다, VmHost::MakeLiteral 계약).
using ScriptLiteralBind = Result<ScriptLiteralValue> (*)(void* context,
                                                         const ScriptLiteralRequest& request,
                                                         StringBuilderBase& reason) noexcept;
using ScriptLiteralMake = sparks::VmFaultKind (*)(void* context, uint64 value,
                                                  sparks::VmHostCall& call) noexcept;

// 하드 에셋 리터럴(기대 타입이 에셋 `T`·`T?`인 `Asset(...)`)의 공급자 종류 이름이다(25장 29.32절
// c4-D1). 하드 리터럴의 링크 이름은 대상 타입 표기라 종류마다 다르므로, 이름으로 찾은 공급자가
// 없고 대상 TypeId가 있으면 이 종류의 공급자를 쓴다(ScriptAssets bridge가 등록한다).
inline constexpr StringView ScriptHardAssetLiteralKind = "Asset";

// 리터럴 참조가 하드 에셋 리터럴인지다. type은 참조의 표시 이름(대상 타입 표기 — `Soft<T>`면
// 아니다), target은 참조가 실은 대상 에셋 타입이다(에셋 리터럴이 아니면 0). host의 링크와 쿠킹의
// 의존 수집(ScriptGame ScriptAssetUses)이 같은 규칙을 쓴다.
ROCKS_SCRIPTRUNTIME_API bool IsHardAssetLiteral(StringView type, TypeId target) noexcept;

// 리터럴 종류 하나의 공급자다(22절 a-D4). kind는 리터럴 결과 타입 이름의 `<` 앞부분이다(`Text`·
// `InputAction`·`CVarRef`·`Soft`·하드 참조 에셋 타입 이름). context는 runtime보다 오래 산다.
//   ScriptLiteralProvider action{"InputAction", &actions, &BindAction, &MakeAction};
//   runtime.RegisterLiteralProvider(action);
struct ScriptLiteralProvider {
    StringView kind;
    void* context = nullptr;
    ScriptLiteralBind bind = nullptr;
    ScriptLiteralMake make = nullptr;
};

// host 언어 함수 함수다(22절 a-D3·a-D4). bind는 링크 때 전체 이름(타입 인자 포함 —
// `CVars.Find<int>`)과 피연산자 서술자(SparksVm 6a절)로 값 번호를 정하거나 거부한다(아는 서술자가
// 아니면 거부). typeArgument는 첫 타입 인자의 안정 ID다(타입 인자가 없거나 ID가 없는 타입 —
// `int` 등 — 이면 0, 21장 25.12절 d5-D1 — `Settings.Get<GameplaySettings>`). call은 CALLL마다 창을
// 읽고 결과를 쓴다(CALLN 창 — 값을 바꾸는 메서드는 수신자 창 0번에 돌려준다).
using ScriptLanguageBind = Result<uint64> (*)(void* context, StringView name, StringView descriptor,
                                              TypeId typeArgument,
                                              StringBuilderBase& reason) noexcept;
using ScriptLanguageCall = sparks::VmFaultKind (*)(void* context, uint64 value,
                                                   sparks::VmHostCall& call) noexcept;

// host 언어 함수 하나다(VM `Deferred` 테이블의 이름 — `Time.Delta`·`CVars.Find` 등, 타입 인자는 뗀
// 이름). 초기값 캡처 중에는 부르지 않는다(SL 필드 초기값은 상수식 — CALLN과 같다). context는
// runtime보다 오래 산다.
// access는 외부 모듈의 권한 판정에 쓰는 분류다(ScriptAccess.h — 적지 않으면 외부 모듈에 열지
// 않는다).
struct ScriptLanguageFunction {
    StringView name;
    void* context = nullptr;
    ScriptLanguageBind bind = nullptr;
    ScriptLanguageCall call = nullptr;
    ScriptAccess access = ScriptAccess::Unspecified;
};

// C++ 함수 없이 host가 정의하는 엔진 함수다(Docs/Design/ScriptRuntime/25-EI4-Plan.ko.md 29.18절
// b-D2·b-D6 — `World.Spawn`처럼 문맥 객체 모듈이 모르는 기능을 bridge 모듈이 맡는다). 링크는 엔진
// 함수 참조의 (주인, 안정 ID)가 같으면 reflection 조회 대신 이 정의로 묶는다(host 정의 이벤트와
// 같은 모양 — 15장 19.14절 f3e-D1). owner는 schema에서 함수를 선언한 엔진 클래스, id는 schema
// `functions`의 ID, name은 로그용 이름이다. bind·call은 host 언어 함수와 같다(bind의 name은 참조
// 이름, typeArgument는 0이다 — call은 CALLN 창, 수신자 Ref 창 0번). context는 runtime보다 오래
// 산다.
//
// 사용 예:
//   const ScriptHostFunctionDesc spawn{worldType, spawnId, "World.Spawn", &bridge, &BindSpawn,
//                                      &CallSpawn};
//   (void)runtime.DefineHostFunction(spawn);   // 모듈을 더하기 전에
// access는 host 언어 함수와 같다.
struct ScriptHostFunctionDesc {
    TypeId owner{};
    Guid id{};
    StringView name;
    void* context = nullptr;
    ScriptLanguageBind bind = nullptr;
    ScriptLanguageCall call = nullptr;
    ScriptAccess access = ScriptAccess::Unspecified;
};

// host 정의 엔진 함수나 이벤트 하나의 신원이다(ScriptHost::HostFunctionAt·HostEventAt). name은
// ScriptHost가 살아 있는 동안 유효하다.
struct ScriptHostDefinition {
    // 멤버를 가진 엔진 타입이다.
    TypeId owner{};
    Guid id{};
    StringView name;
};

// Sparks `override fn` 하나가 재정의한 엔진 함수의 변환 계획이다(Docs/Design/ScriptRuntime/
// 44-EI10d.ko.md 33.10절 d-D3 — ScriptHost::PlanOverride가 채운다). function·functionOps는 owner
// lease가 붙잡은 schema·연산표(생성 대리가 만드는 호출 frame의 배치)다. structTypes·structLayouts는
// 매개변수 순의 엔진 struct 값 형식 lease·host 배치 번호이고(엔진 struct가 아닌 칸은 빈 lease·0),
// resultStruct·resultLayout은 결과(Result·Optional 안 값 포함)가 엔진 struct일 때의 것이다.
struct ScriptOverridePlan {
    explicit ScriptOverridePlan(Allocator& allocator) noexcept
        : structTypes(allocator), structLayouts(allocator) {
    }

    TypeLease owner;
    const FunctionSchema* function = nullptr;
    const RuntimeFunctionOps* functionOps = nullptr;
    Array<TypeLease> structTypes;
    Array<usize> structLayouts;
    TypeLease resultStruct;
    usize resultLayout = 0;
};

// host 언어 이벤트 함수다(20장 24.8절 c3-D3). bind는 링크 때 Event 참조
// 이름(`InputAction.Started`)과 서술자로 값 번호를 정하거나 거부한다. connect는 그 이벤트 연결
// 하나(publisher를 subscriber instance가 듣는다 — 둘 다 VM 값)가 생겼을 때, disconnect는 없어졌을
// 때 한 번씩 불린다(VM 통지 짝 — VmHost::OnEventConnected). connect 실패는 할당 실패만이다(그
// 연결이 만들어지지 않는다). key는 VmSession::PostNativeTo에 쓸 정규 key이고 글자는 runtime만큼
// 산다. VM을 다시 부르지 않는다.
using ScriptLanguageEventBind = Result<uint64> (*)(void* context, StringView name,
                                                   StringView descriptor,
                                                   StringBuilderBase& reason) noexcept;
using ScriptLanguageEventConnect = Result<void> (*)(void* context, uint64 value, uint64 publisher,
                                                    uint64 subscriber,
                                                    const sparks::VmEventKey& key) noexcept;
using ScriptLanguageEventDisconnect = void (*)(void* context, uint64 value, uint64 publisher,
                                               uint64 subscriber) noexcept;

// host 언어 이벤트 하나다(SL 부록 B 언어 이벤트 — 안정 ID 없는 Event 참조, 예
// `InputAction.Started`). 같은 발행자를 여러 instance가 듣되 각자 자기 소스에서 받는 이벤트는
// 공급자가 `VmSession::PostNativeTo`로 그 구독자에게만 낸다. context는 runtime보다 오래 산다.
//
// 사용 예:
//   const ScriptLanguageEvent started{"InputAction.Started", &bridge, &BindPhase, &ConnectPhase,
//                                     &DisconnectPhase};
//   (void)runtime.RegisterLanguageEvent(started);   // 모듈을 더하기 전에
struct ScriptLanguageEvent {
    StringView name;
    void* context = nullptr;
    ScriptLanguageEventBind bind = nullptr;
    ScriptLanguageEventConnect connect = nullptr;
    ScriptLanguageEventDisconnect disconnect = nullptr;
    // 외부 모듈의 권한 판정에 쓰는 분류다(ScriptAccess.h).
    ScriptAccess access = ScriptAccess::Unspecified;
};

// Sparks VM의 엔진 host다(Docs/Design/ScriptRuntime/README.ko.md — EI2). ObjectRegistry 하나에
// 묶이고 그 Registry보다 먼저 소멸한다(SR-D2 — VM의 Ref 값은 이 Registry 안의 handle이다). 모든
// 함수는 Registry 소유 스레드에서만 부른다(SR-D11).
//
// handle 표현(SR-D2): VM Ref 값(u64) = 상위 32비트 slot, 하위 32비트 generation. 0은 null이다.
// 생존(IsAlive): Registry에서 Alive인 객체만 살아 있다. 파괴 요청·Discard·cutoff·회수는
// 죽었다(Registry 접근도 Destroyed다, FunctionReflection FD8). World의 파괴 대기(SparksBinding B12
// PendingDestroy — Registry로는 아직 Alive)는 SetPendingDestroyQuery가 알려 준다. 스크립트
// 관찰(IsVisible)은 파괴 대기도 null로 읽는다 — 정리 hook의 같은 수명
// 묶음(SetLifetimeBundleQuery)만 예외다(ScriptRuntime 12장 15절 b2-D7). VM 밖으로 나가는
// 참조(native 인자, 엔진 필드·struct·컨테이너 쓰기)도 그 호출의 관찰 문맥으로 같은 규칙을 쓴다.
//
// 엔진 묶기(SR-D4): 엔진 참조는 REFS의 선언 ID·주인 TypeId로 TypeRegistry에서 찾고, 서술자는 런타임
// schema로 만든 서술자와 글자로 대조한다. 값 대응(SR-D6)은 Bool·정수·실수(Scalar — 실수는 f64
// 비트), enum(Scalar — Hidden을 뺀 case 번호, SparksBinding B4), 객체 참조(Ref — Sparks `T?`라
// `?<x>`), 문자열(Buf), Soft(Scalar 3 — EI2f3), 수학 미러(f64 Scalar 묶음 — EI2f4)이고 그 밖의
// 형식·Result 반환 함수·계산 속성·문맥·리터럴은 묶기를 거부한다(사유를 남긴다 — EI2f·EI3·EI5).
// 로드·유지 자원은 EI4. 필드 읽기·쓰기는 PathRead·PathWrite(변경 통지·객체 밖 필드 포함), 함수
// 호출은 FunctionCall이다. 파괴 지연 대상에는 Const 함수와 읽기만 하고, 그 밖의 호출·쓰기는 효과
// 없이 건너뛴다(결과 자리는 0 값 — SparksBinding B12).
class ROCKS_SCRIPTRUNTIME_API ScriptHost final : public sparks::VmHost {
public:
    // registry·access는 이 host보다 오래 산다.
    ScriptHost(Allocator& allocator, ObjectRegistry& registry,
               const ObjectAccessContext& access) noexcept;

    ScriptHost(const ScriptHost&) = delete;
    ScriptHost& operator=(const ScriptHost&) = delete;
    // 스크립트 `Loc` 패턴 Text를 놓는다(ScriptHostTexts.cpp).
    ~ScriptHost() noexcept;

    // host 저장소의 할당자다(공급자 함수의 임시 저장소 — 22절 a-D5).
    Allocator& GetAllocator() const noexcept {
        return *allocator_;
    }

    // 에셋 id ↔ VM `Soft<T>` 두 slot(AssetLo = Guid::low, AssetHi = Guid::high — host 약속, 12절
    // EI2f3)이다. 필드·인자·반환(EI2f3), 스크립트 Soft 필드의 객체 밖 연산(EI2f8a), 로드 요청
    // `Soft.Load`(EI4a), Asset 리터럴·Assets.Find(EI4a3)가 모두 이 한 쌍을 쓴다.
    static void AssetSlots(const Guid& asset, uint64& lo, uint64& hi) noexcept {
        lo = asset.low;
        hi = asset.high;
    }

    static Guid AssetOfSlots(uint64 lo, uint64 hi) noexcept {
        return Guid{hi, lo};
    }

    // 엔진 → VM: 에셋 id를 Sparks Soft 값 slot들로 쓴다(count는 ScriptSoftSlots·
    // ScriptOptionalSoftSlots — 25장 29.30절 c3-D2). count 3의 빈 id는 없음(모든 slot 0)이다.
    // count 2(`Soft<T>`)에는 빈 값이 없으므로 빈 id는 member 이름으로 원인 로그를 남기고
    // InvalidArgument다. 그 밖의 count도 원인 로그 뒤 InvalidArgument다(계약 위반).
    //   uint64 slots[ScriptSoftSlots];
    //   ScriptHost::SoftSlotsOf(id, ScriptSoftSlots, "Icon", slots); // slots = [lo, hi]
    static Result<void> SoftSlotsOf(const Guid& asset, uint32 count, StringView member,
                                    uint64* slots) noexcept;
    // VM → 엔진: slot들(SoftSlotsOf와 같은 count)의 에셋 id다(빈 id는 빈 참조 — count 2의 [0, 0]은
    // 아직 지정하지 않은 `@edit` 칸이다, c3-D1). VM이 만들 수 없는 count 3 값([2, …], 에셋 0인
    // 있음, slot이 남은 없음)이나 그 밖의 count면 member 이름으로 원인 로그를 남기고 거짓이다.
    static bool SoftOfSlots(const uint64* slots, uint32 count, StringView member,
                            Guid& out) noexcept;

    // Scalar 값 하나의 최대 slot 수다(수학 미러 Transform — Location 3·Rotation 4·Scale 3, 12절
    // EI2f4).
    static constexpr usize MaxValueSlots = 10;
    // 감시(`on X.F.Changed`)할 수 있는 Scalar 값의 최대 slot 수다(Optional 수학 값 = 있음 1 + 미러
    // — 18절 e1-D5, host 사본 칸 크기).
    static constexpr usize MaxChangedSlots = 16;

    // Scalar 값 형식 value의 VM slot들이다(SlotsOf(type.kind)개 — 실수는 f64 비트, enum은 case
    // 번호, Soft는 [있음, AssetLo, AssetHi]). 대응하는 case가 없는 enum 값·객체 경로가 있는 Soft
    // 값이면 원인 로그 뒤 거짓이다. 스크립트 필드의 객체 밖 연산(enum — 12절 EI2f8b)도 쓴다.
    bool ScalarsOf(const ValueType& type, const FieldValue& value,
                   uint64 (&slots)[MaxValueSlots]) noexcept;
    // VM slot들(SlotsOf(type.kind)개)을 type의 FieldValue로 옮긴다. VM이 만들 수 없는 값(없는
    // enum case, 있음 마커가 0·1 밖이거나 에셋 없는 Soft)이면 거짓이다.
    bool FromScalars(const ValueType& type, const uint64* slots, FieldValue& out) noexcept;
    // 엔진 struct type의 host 배치 번호다(처음이면 struct 스키마로 만든다 — 대응하는 멤버가 없으면
    // Unsupported, struct가 아니면 NotFound).
    Result<usize> StructLayoutIndex(TypeId type) noexcept;
    // 엔진 struct 값(type — value는 그 C++ 값, 읽기만 한다)을 VM struct 버퍼로 만든다(15장 19.13절
    // f3d — 물리 hook의 `HitResult` 인자). 호출자가 execution.Release로 놓는다. 실패: struct가
    // 아니면 NotFound, 대응하는 멤버가 없으면 Unsupported, 읽기 오류는 그 오류, 할당 실패는
    // OutOfMemory다.
    Result<sparks::VmBuffer*> StructValueToVm(sparks::VmExecution& execution, TypeId type,
                                              const void* value) noexcept;
    // layout과 그 중첩 struct 멤버의 배치가 struct의 모든 멤버를 대응하는지다(배치 밖 멤버 — Guid·
    // 컨테이너·엔진 struct 내부 Optional 멤버 등 — 가 없으면 참, 12절 EI2f8c: 스크립트 struct
    // 필드는 VM이 값을 쥐므로 배치 밖 멤버는 값이 사라진다. 수학 Optional 멤버는 배치 안이다 —
    // 23장 27.3절).
    bool LayoutCoversAllMembers(usize layout) noexcept;
    // 엔진 struct 값(target — 그 struct 값에서 시작한 경로 대상, 깊이 0)을 host 배치 layout의 VM
    // struct 버퍼로 만든다(스크립트 struct 필드의 객체 밖 준비 — 12절 EI2f8c). 읽기 실패는 그
    // 오류, 할당 실패는 OutOfMemory.
    Result<sparks::VmBuffer*> StructBufferOf(sparks::VmExecution& execution,
                                             const PathTarget& target, usize layout) noexcept;
    // VM struct 버퍼 value(layout 모양 — 어긋나면 TypeMismatch)의 멤버를 target(깊이 0)에 모두
    // 쓴다(스크립트 struct 필드의 load — target이 AcceptingReadOnlyWrites면 ReadOnly 멤버도 쓴다).
    Result<void> WriteStructValue(const PathTarget& target, usize layout,
                                  const sparks::VmBuffer& value) noexcept;
    // WriteStructValue의 기본 이미지 판(Sparks struct 등록 — 12절 EI2f8e3d): target은 막 기본
    // 생성한 값이고, 객체 참조 멤버는 null이어야 하며(SL 상수식은 객체를 만들 수 없다 — 아니면
    // TypeMismatch) 쓰지 않는다(값은 이미 null — 기대 클래스가 아직 등록되지 않았을 수 있다).
    // ReadOnly 멤버는 target이 AcceptingReadOnlyWrites일 때 쓴다.
    Result<void> WriteStructDefaults(const PathTarget& target, usize layout,
                                     const sparks::VmBuffer& value) noexcept;

    // 묶인 Registry다(묶였을 때만 부른다 — Bound).
    ObjectRegistry& Registry() const noexcept {
        return *registry_;
    }

    // Registry에 묶였는지다(16장 20.1절 g1-D3 — travel 사이에는 묶이지 않는다).
    bool Bound() const noexcept {
        return registry_ != nullptr;
    }

    // host를 registry(null이면 묶지 않음)에 묶는다(16장 g1-D3 — ScriptRuntime::ReleaseWorld·
    // BindRegistry가 부른다). 문맥 객체를 비운다. 묶이지 않은 동안 ToVm은 null이 아닌 handle에
    // WrongContext, FromVm은 null handle이다. 같은 TypeRegistry인지는 부르는 쪽이 본다.
    void BindRegistry(ObjectRegistry* registry, const ObjectAccessContext& access) noexcept;

    const ObjectAccessContext& Access() const noexcept {
        return access_;
    }

    // 엔진 handle을 VM Ref 값으로 바꾼다. null은 0이다. 이 Registry의 handle이 아니면
    // WrongContext다 (VM에 다른 Registry의 handle을 넘기지 않는다).
    Result<uint64> ToVm(ObjectHandle handle) const noexcept;

    // VM Ref 값을 이 Registry의 handle로 되살린다(0은 null handle). 검증 전 값이다 — 쓰는 쪽은 늘
    // Registry의 생존·문맥 검사를 거친다(살아 있는지는 IsAlive가 본다).
    ObjectHandle FromVm(uint64 value) const noexcept;
    // 살아 있는 object가 expected 타입(엔진·Sparks 클래스는 기반 사슬, 엔진 interface는 구현
    // 테이블)이 아닌지다(12절 EI2f8d2b — Core 쓰기 검증의 native 파생은 같은 C++ 기반의 다른 Sparks
    // 클래스를 가르지 못한다). 타입을 얻지 못하는 객체(죽음 — weak는 null로 읽힌다, 다른 Registry는
    // ToVm이 거부한다)와 expected 0(Object)은 거짓이다.
    bool IsOtherTypeObject(ObjectHandle object, TypeId expected) const noexcept;

    // 문맥 이름 kind(`World` 등)가 가리킬 객체를 둔다(19.1절 f1-D2 — ScriptWorld가 World마다 문맥
    // 객체를 둔다). null이면 비운다: 그 문맥을 읽는 명령은 ContractViolation fault이고(원인 Error는
    // 종류마다 한 번), 경로 소스(`on World.X`)는 연결이 없다. 이미 맺은 연결은 그대로다(다시 풀 때
    // 바뀐다). 실패: 이 Registry의 handle이 아님 WrongContext, kind가 Count 이상 InvalidArgument.
    //
    // 사용 예:
    //   (void)runtime.Host().SetContext(ScriptContextKind::World, worldContext);
    Result<void> SetContext(ScriptContextKind kind, ObjectHandle context) noexcept;

    // 문맥 이름 kind에 둔 객체다(없으면 null).
    ObjectHandle Context(ScriptContextKind kind) const noexcept;

    // World의 파괴 지연 대상인지 묻는 함수다(SparksBinding B12 PendingDestroy — Registry로는 Alive,
    // FunctionReflection FD8). 할당하지 않고 사용자 코드를 부르지 않는 조회여야 한다. EI3가 World로
    // 채운다. null(기본)이면 파괴 지연 대상이 없다. context는 query와 함께 넘기는 사용자 값이다.
    //
    // 사용 예:
    //   host.SetPendingDestroyQuery(
    //       [](void* world, ObjectHandle object) noexcept {
    //           return static_cast<World*>(world)->IsPendingDestroy(object);
    //       },
    //       &world);
    using PendingDestroyQuery = bool (*)(void* context, ObjectHandle object) noexcept;
    void SetPendingDestroyQuery(PendingDestroyQuery query, void* context) noexcept {
        pendingQuery_ = query;
        pendingContext_ = context;
    }

    // 객체의 수명 묶음(같이 정리되는 단위 — World는 Actor, Component는 소유 Actor)을 묻는 함수다
    // (ScriptRuntime 12장 15절 b2-D7). 파괴 대기 객체는 파괴 대기인 viewer(정리 hook의 self)와 같은
    // 묶음일 때만 스크립트에 보인다. 대상이 파괴 대기일 때만 불린다. 할당하지 않고 사용자 코드를
    // 부르지 않는 조회여야 한다. null(기본)이거나 묶음이 null인 객체는 자기 자신만 같은 묶음이다.
    //
    // 사용 예:
    //   host.SetLifetimeBundleQuery(
    //       [](void* world, ObjectHandle object) noexcept {
    //           return static_cast<World*>(world)->GetOwningActor(object);
    //       },
    //       &world);
    using LifetimeBundleQuery = ObjectHandle (*)(void* context, ObjectHandle object) noexcept;
    void SetLifetimeBundleQuery(LifetimeBundleQuery query, void* context) noexcept {
        bundleQuery_ = query;
        bundleContext_ = context;
    }

    // 객체의 시작 hook이 곧 돌 것인지 묻는 함수다(58장 rp-D4). 참이면 그 객체의 RPC가 시작 뒤까지
    // 기다린다. root에는 RPC의 순서를 함께 지키는 묶음(World는 소유 Actor)을 둔다. 할당하지 않고
    // 사용자 코드를 부르지 않는 조회여야 한다. null(기본)이면 기다리지 않는다.
    //
    // 사용 예:
    //   host.SetStartWaitQuery(
    //       [](void* context, ObjectHandle object, ObjectHandle& root) noexcept {
    //           World& world = *static_cast<World*>(context);
    //           root = world.GetOwningActor(object);
    //           return world.WaitsForStartHook(object);
    //       },
    //       &world);
    using StartWaitQuery = bool (*)(void* context, ObjectHandle object,
                                    ObjectHandle& root) noexcept;
    void SetStartWaitQuery(StartWaitQuery query, void* context) noexcept {
        startWaitQuery_ = query;
        startWaitContext_ = context;
    }

    // 객체의 Random stream seed를 묻는 함수다(SL 6.3절 — null handle은 instance 없는 실행의
    // stream). 객체마다 처음 Random을 쓸 때 한 번 불린다. 사용자 코드를 부르지 않아야 한다.
    // null(기본)이면 handle 값에서 만든다(World가 없는 host).
    //
    // 사용 예:
    //   host.SetRandomSeedQuery(
    //       [](void* world, ObjectHandle object) noexcept {
    //           return static_cast<World*>(world)->RandomSeedOf(object);
    //       },
    //       &world);
    using RandomSeedQuery = uint64 (*)(void* context, ObjectHandle object) noexcept;
    void SetRandomSeedQuery(RandomSeedQuery query, void* context) noexcept {
        seedQuery_ = query;
        seedContext_ = context;
    }

    // VM이 Sparks 클래스 필드의 값을 바꿨을 때(OnFieldWritten — handle은 VM Ref 값, fieldId는 그
    // 필드의 FieldId) 부를 함수다(ScriptRuntime 10절 — runtime이 마커만 켜고 FlushFieldWrites가
    // 통지한다). 할당하지 않고 VM을 다시 부르지 않아야 한다. null이면 버린다.
    using FieldWriteSink = void (*)(void* context, uint64 handle, Guid fieldId) noexcept;
    void SetFieldWriteSink(FieldWriteSink sink, void* context) noexcept {
        writeSink_ = sink;
        writeContext_ = context;
    }

    // ---- VmHost ----
    // host가 묶은 엔진 Event 하나다(Docs/Design/ScriptRuntime/13-EI3c-EI3d.ko.md d1-D2). 같은 (주인
    // 타입, FieldId)는 하나를 같이 쓰고 이 host와 수명이 같다(주소가 바뀌지 않는다 — name이 VM
    // 정규 key 글자다).
    struct EventBinding {
        explicit EventBinding(Allocator& allocator) noexcept
            : name(allocator), structTypes(allocator), structLayouts(allocator) {
        }

        TypeLease owner; // 이벤트 필드를 가진 타입(연산 테이블·schema 수명)
        TypeId ownerId{};
        Guid field{};
        const FieldSchema* schema = nullptr;
        const RuntimeEventOps* ops = nullptr;
        String name; // 정규 key 이름(처음 묶은 참조 이름)
        // 인자마다(eventParameters 순): 엔진 struct면 값 형식 lease와 host 배치 번호(묶을 때 한 번
        // — 발행마다 다시 찾지 않는다, 13장 d1b2 리뷰), 아니면 빈 lease.
        Array<TypeLease> structTypes;
        Array<usize> structLayouts;
        // Changed 소스(18절 e1-D2)면 참이다: target은 통지 대상(저장 필드 FieldId 또는 계산 속성
        // getter FunctionId), reader는 값을 읽는 필드 묶음 번호(GETF id —
        // VmSession::ReadHostField), bank·slots는 그 창 배치다. 그때 field·schema·ops는 비어 있다.
        bool changed = false;
        Guid target{};
        uint64 reader = 0;
        uint8 bank = 0;
        uint8 slots = 0;
        // host 정의 이벤트(15장 19.14절 f3e-D1)면 정의 번호 + 1이다: 그때 field는 정의 ID이고
        // schema·ops는 비어 있다(C++ 구독이 없다 — 연결은 VM 발행자별 테이블에만 있다).
        uint32 hosted = 0;
        // 언어 이벤트(20장 24.8절 c3-D3)면 공급자 번호 + 1과 bind 값이다(연결 통지는 공급자로
        // 간다). 그때 field·schema·ops는 비어 있다.
        uint32 language = 0;
        uint64 languageValue = 0;
    };

    // 묶음 id(Bind 결과 — 1부터)의 엔진 Event다(없으면 nullptr).
    const EventBinding* EventBindingOf(uint64 id) const noexcept;

    // host 정의 이벤트의 상한이다(정의 수·정의 하나의 인자 수 — 15장 19.14절 f3e-D1).
    static constexpr usize MaxHostEvents = 64;
    static constexpr usize MaxHostEventParameters = 8;

    // host 정의 이벤트를 더하고 정의 번호(0부터)를 돌려준다(f3e-D1 —
    // ScriptRuntime::DefineHostEvent가 모듈 링크 전에 부른다). 실패(원인 Error 로그): 주인·ID가 0,
    // 같은 ID의 정의, 인자 상한 초과, struct 인자 둘 이상, script 배치가 없는 struct 인자는
    // InvalidArgument, 정의 상한은 CapacityExceeded, 할당 실패는 OutOfMemory다.
    Result<uint32> DefineHostEvent(const ScriptHostEventDesc& desc) noexcept;

    // host 정의 엔진 함수의 상한이다(25장 29.18절 b-D6).
    static constexpr usize MaxHostFunctions = 64;

    // host 정의 엔진 함수를 더한다(b-D6 — ScriptRuntime::DefineHostFunction이 모듈 링크 전에
    // 부른다). 실패(원인 Error 로그): 주인·ID가 0이거나 bind·call이 null이면 InvalidArgument, 같은
    // (주인, ID)의 정의는 AlreadyExists, 정의 상한은 CapacityExceeded, 할당 실패는 OutOfMemory다.
    Result<void> DefineHostFunction(const ScriptHostFunctionDesc& desc) noexcept;

    // host가 정의한 엔진 함수·이벤트를 정의한 순서로 읽는다(진단과 시험 — 선언 파일
    // `<모듈>.sparkbind.json5`에 빠진 정의를 찾는다, 53장 a-D6). index는 수보다 작아야 한다.
    //
    // 사용 예:
    //   for (usize at = 0; at < host.HostFunctionCount(); ++at) {
    //       const ScriptHostDefinition function = host.HostFunctionAt(at);   // name == "Spawn"
    //   }
    usize HostFunctionCount() const noexcept {
        return hostFunctions_.Size();
    }

    ScriptHostDefinition HostFunctionAt(usize index) const noexcept {
        const HostFunction& function = hostFunctions_[index];
        return {function.owner, function.id, function.name.View()};
    }

    ScriptHostDefinition HostEventAt(usize index) const noexcept {
        const HostEvent& event = hostEvents_[index];
        return {event.owner, event.id, event.name.View()};
    }

    // 리터럴 공급자·host 언어 함수 테이블의 상한이다(22절 a-D4).
    static constexpr usize MaxLiteralProviders = 32;
    static constexpr usize MaxLanguageFunctions = 64;

    // 리터럴 공급자·host 언어 함수를 더한다(22절 a-D4 — ScriptRuntime이 모듈 링크 전에 부른다).
    // 이름은 복사한다. 실패: 이름이 비었거나 함수가 null이면 InvalidArgument, 같은 이름(내장 Tag
    // 포함)은 AlreadyExists, 상한은 CapacityExceeded, 할당 실패는 OutOfMemory다(모두 원인 Error
    // 로그).
    Result<void> AddLiteralProvider(const ScriptLiteralProvider& provider) noexcept;
    Result<void> AddLanguageFunction(const ScriptLanguageFunction& function) noexcept;

    // 언어 이벤트 테이블의 상한이다(20장 24.8절 c3-D3).
    static constexpr usize MaxLanguageEvents = 16;

    // 언어 이벤트 공급자를 더한다(c3-D3 — ScriptRuntime이 모듈 링크 전에 부른다). 이름은 복사한다.
    // 실패(원인 Error 로그): 이름이 비었거나 함수가 null이면 InvalidArgument, 같은 이름은
    // AlreadyExists, 상한은 CapacityExceeded, 할당 실패는 OutOfMemory다.
    Result<void> AddLanguageEvent(const ScriptLanguageEvent& event) noexcept;

    // 외부 모듈이 권한 안의 기능만 쓰는지 본다(Docs/Design/SparksRelease.ko.md 7.3절). 링크 전에
    // 부르고 아무것도 바꾸지 않는다. module은 verifier를 지난 것이어야 한다. 공급자와 host 정의
    // 함수를 모두 등록한 뒤라야 분류를 안다. 실패(reason에 처음 어긋난 이름): 권한이 없으면
    // PermissionDenied, 엔진 함수가 이 빌드에 없으면 조회 오류(NotFound 등)다.
    //
    // 사용 예:
    //   StringBuilder<256> reason(allocator);
    //   if (auto allowed = host.CheckModuleAccess(module, ScriptPermissions::None, reason);
    //       !allowed) {
    //       // reason: "the function 'Saves.Save' needs the Storage permission, ..."
    //   }
    Result<void> CheckModuleAccess(const sparks::BytecodeModule& module,
                                   ScriptPermissions permissions,
                                   StringBuilderBase& reason) noexcept;

    // Sparks 클래스 필드가 VM 전용인지다(엔진 필드로 싣지 않는다): 유지 자원 필드(10절)와
    // `InputAction`·`InputAction?` 필드(20장 24.5절 c2-D4 — 엔진 대응은 EI5g)다.
    static bool IsVmOnlyClassField(const sparks::BytecodeModule& bytecode,
                                   const sparks::BytecodeTypeField& field) noexcept;
    // `InputAction`·`InputAction?` 필드인지다(Ref 1 slot — 엔진 칸은 액션 id Guid, 23장 27.13절
    // g5-D3).
    static bool IsInputActionClassField(const sparks::BytecodeModule& bytecode,
                                        const sparks::BytecodeTypeField& field) noexcept;
    // `CVarRef<T>`·`CVarRef<T>?` 필드인지다(21장 d-D9 — VM 전용, 엔진 노출 attribute는 거부).
    static bool IsCVarRefClassField(const sparks::BytecodeModule& bytecode,
                                    const sparks::BytecodeTypeField& field) noexcept;

    // host 값 종류의 생존 질의와 선택 연산(ScriptHostValueOps — id 변환·해제·로드 조회·타입
    // 마커)을 둔다(20장 24.5절 c2-D2 — ScriptRuntime이 모듈 링크 전에 부른다). context는
    // runtime보다 오래 산다. 실패(원인 Error 로그): kind가 None·Count 밖이거나 query가 null이거나
    // id 변환의 한쪽만 있으면 InvalidArgument, 이미 있는 종류는 AlreadyExists.
    Result<void> AddHostValueKind(ScriptHostValueKind kind, ScriptHostValueQuery query,
                                  void* context, ScriptHostValueOps ops = {}) noexcept;

    // 대상 타입 type의 값을 어떤 host 값 종류가 맡는지다(claimsType — 25장 29.5절 a1-D8). 맡는
    // 종류가 있으면 그 종류, 없으면 None이다.
    ScriptHostValueKind HostValueKindOfType(TypeId type) const noexcept;

    // VM host 값 value(kind 종류 또는 0)의 엔진 id다(23장 27.13절 g5-D2 — 0은 빈 Guid). member는
    // 원인 로그의 자리 이름이다. 실패(원인 Error 로그): 다른 종류·객체 handle이면 TypeMismatch,
    // 종류에 id 변환이 없으면 WrongContext, 모르는 번호면 InvalidArgument.
    Result<void> HostValueToId(ScriptHostValueKind kind, uint64 value, StringView member,
                               Guid& out) const noexcept;

    // 엔진 id의 VM host 값이다(빈 Guid는 0 — 없음). target은 자리의 대상 타입(fromId에 그대로 —
    // 대상이 없으면 빈 TypeId), required는 `T?`가 아닌 자리라 없음을 받지 않는지다(25장 29.7절
    // a2-D5). 실패(원인 Error 로그): 필수 자리의 빈 Guid InvalidArgument, 종류에 id 변환이 없으면
    // WrongContext, 그 종류가 받지 못한 id면 InvalidArgument.
    Result<uint64> HostValueOfId(ScriptHostValueKind kind, const Guid& id, StringView member,
                                 TypeId target = TypeId{}, bool required = false) const noexcept;

    // 내장 Tag 리터럴·`Tag.Find`·`TagSet.*`가 쓰는 태그 사전이다(22절 a-D5·a-D6 — null이면 없음,
    // 이 host보다 오래 산다). 바꾸는 규칙은 ScriptRuntime::SetTagDictionary가 지킨다.
    void SetTagDictionary(const tags::TagDictionary* dictionary) noexcept {
        tags_ = dictionary;
    }

    const tags::TagDictionary* TagDictionary() const noexcept {
        return tags_;
    }

    // ---- Text 값(19장 23.2절 b-D5·b-D6 — ScriptHostTexts.cpp) ----
    // VM Text 버퍼의 host 값 해제 hook이다(context는 이 host — VmExecution::SetHostValueHooks).
    // host 값은 host allocator에 둔 엔진 Text 하나의 주소다. ScriptRuntime이 session 실행 문맥에
    // 둔다(host가 session보다 오래 산다).
    static void ReleaseTextValue(void* context, uint64 value) noexcept;
    // VM Text 버퍼의 host 값 같음 hook이다(23.11절 — Changed·초기값 캡처). 엔진 Text의
    // IsIdentical(이력 구조 같음 — UE FText::IdenticalTo)이다.
    static bool SameTextValue(void* context, uint64 left, uint64 right) noexcept;
    // 엔진 Text를 VM 값으로 만든다(참조 하나 — 호출자가 창에 두거나 놓는다). 보일 글자가 없는
    // Text(!IsValid·IsEmpty)는 null이다(빈 Text = 없음, b-D5). 실패: 실행 문맥에 해제 hook이 없으면
    // WrongContext(원인 Error 로그), 할당 실패는 OutOfMemory다.
    Result<sparks::VmBuffer*> TextBufferOf(sparks::VmExecution& execution,
                                           const Text& text) noexcept;
    // VM Text 값의 엔진 Text다(null 버퍼는 out = nullptr — 빈 Text). 버퍼 종류가 Text가 아니면
    // 거짓이다(계약 위반 — 호출자가 ContractViolation으로 돌려준다). out은 버퍼가 살아 있는 동안
    // 유효하다.
    static bool TextOfBuffer(const sparks::VmBuffer* buffer, const Text*& out) noexcept;
    // 스크립트 `Loc` 테이블의 패턴 수다(키·원문 쌍마다 하나 — 같은 쌍은 다시 묶어도 하나, 시험).
    usize LocPatternCount() const noexcept {
        return locPatterns_.Size();
    }

    // ---- 엔진 태그 값 변환(18장 22.5절 a2-D3 — 사전이 묶여 있어야 한다, member는 로그 이름) ----
    // 엔진 → VM `Tag?`: 빈 Guid는 없음, 사전에 없는 Guid도 없음이고 member 이름으로 Warning을
    // 남긴다. slots는 TagSlots개(있음 마커·이름 번호)다.
    void TagSlotsOf(Guid id, StringView member, uint64* slots) const noexcept;
    // 엔진 → VM `Tag`(없음이 없다): 저장 id의 이름 번호다. 빈·사전에 없는 id는 0이다(로그 없음 —
    // 호출자가 계약 위반을 알린다).
    uint64 TagNumberOf(Guid id) const noexcept;
    // 엔진 → VM `TagSet`: 빈·모르는 id를 빼고(뺀 수를 Warning으로) 정렬·중복 제거한 버퍼다(비면
    // null). 할당 실패는 OutOfMemory다.
    Result<sparks::VmBuffer*> TagSetOf(sparks::VmExecution& execution, Span<const Guid> ids,
                                       StringView member) noexcept;
    // TagSetOf의 번호 목록이다(빈·모르는 id를 뺀 정렬·중복 제거 번호 — out을 바꾼다).
    Result<void> TagNumbersOf(Span<const Guid> ids, StringView member, Array<uint64>& out) noexcept;
    // VM → 엔진 `Tag?`: 없음은 빈 Guid다. 번호가 이 사전 밖이면 거짓이다(계약 위반 — 원인 로그).
    bool GuidOfTagSlots(const uint64* slots, StringView member, Guid& out) const noexcept;
    // VM → 엔진 `TagSet`: 명시 태그 번호 순 저장 id다. 버퍼 종류·번호가 맞지 않으면
    // InvalidArgument(원인 로그), 할당 실패는 OutOfMemory다.
    Result<void> GuidsOfTagSet(const sparks::VmBuffer* buffer, StringView member,
                               Array<Guid>& out) noexcept;

    // ---- 클래스 이름 번호(Docs/Design/ScriptRuntime/23-EI5g.ko.md 27.7절 g4a-D1·D2) ----
    // 엔진 → VM `Class<T>`(count 1 — [번호])·`Class<T>?`(count 2 — [있음, 번호]): 클래스 type의
    // slot들이다. null은 모든 slot 0이다. 처음 보는 클래스면 테이블에 더한다(같은 클래스는 늘 같은
    // 번호 — 테이블은 runtime 수명 동안 늘기만 한다). 테이블이 가득 차면(2^32 - 1개) 원인 로그 뒤
    // CapacityExceeded, 할당 실패는 OutOfMemory다.
    //   uint64 slots[2];
    //   host.ClassSlotsOf(TypeIdOf<Enemy>(), 1, slots); // slots[0] = Enemy의 번호
    Result<void> ClassSlotsOf(TypeId type, uint32 count, uint64* slots) noexcept;
    // VM → 엔진: slot들(ClassSlotsOf와 같은 count)의 클래스 TypeId다(번호 0은 null). 테이블 밖
    // 번호나 VM이 만들 수 없는 Optional 마커([1, 0] 등)면 member 이름으로 원인 로그를 남기고
    // 거짓이다(계약 위반).
    bool ClassOfSlots(const uint64* slots, uint32 count, StringView member,
                      TypeId& out) const noexcept;
    // 클래스 이름 테이블의 클래스 수다(시험).
    usize ClassNameCount() const noexcept {
        return classNames_.Size();
    }

    // 정의한 host 이벤트 수다.
    usize HostEventCount() const noexcept {
        return hostEvents_.Size();
    }

    // 정의 번호 event의 인자다(범위 밖이면 빈 목록).
    Span<const ScriptHostEventParameter> HostEventParameters(uint32 event) const noexcept;

    // 정의 번호 event를 묶은 엔진 Event다(어느 모듈도 묶지 않았거나 범위 밖이면 nullptr).
    const EventBinding* HostEventBinding(uint32 event) const noexcept;

    // 엔진 Event의 VM 정규 key다(빈 경로, 묶음 이름 — 글자는 binding 수명).
    static sparks::VmEventKey EventKeyOf(const EventBinding& binding) noexcept {
        return sparks::VmEventKey{StringView(), binding.name.View()};
    }

    // 발행 frame(binding.ops->frameLayout 배치)의 인자를 VM 값으로 바꿔 bank별로 덧붙인다(13장
    // d1-D5·d1b2 — 수·enum·Soft·수학 값·Optional 수는 Scalar, 객체는 Ref, 문자열·엔진 struct·
    // Optional 문자열은 execution의 새 버퍼(없음은 null) — 호출자가 놓는다). 실패: 대응하는 case가
    // 없는 enum 값·유한하지 않은 수 등(InvalidArgument — 원인 로그), 읽기 오류, 할당 실패(그때까지
    // 만든 버퍼는 buffers에 남는다 — 호출자가 놓는다).
    Result<void> EventArgumentsToVm(const EventBinding& binding, const void* frame,
                                    sparks::VmExecution& execution, Array<uint64>& scalars,
                                    Array<uint64>& refs,
                                    Array<sparks::VmBuffer*>& buffers) noexcept {
        return FrameArgumentsToVm(binding.schema->eventParameters, binding.ops->parameters,
                                  binding.structTypes.View(), binding.structLayouts.View(), frame,
                                  execution, scalars, refs, buffers);
    }

    // EventArgumentsToVm의 매개변수 목록판이다(Sparks 클래스 이벤트의 엔진 쪽 발행도 쓴다 — 13장
    // 17.6절 d2d). parameters·ops는 frame 배치의 인자 서술·값 연산이고, structTypes·
    // structLayouts는 엔진 struct 인자의 값 형식 lease·host 배치 번호다(인자 순 — 엔진 struct
    // 인자가 없으면 비어도 된다, 모자라면 Unsupported). 결과·실패는 EventArgumentsToVm과 같다.
    Result<void>
    FrameArgumentsToVm(Span<const ParameterSchema> parameters, Span<const RuntimeParameterOps> ops,
                       Span<const TypeLease> structTypes, Span<const usize> structLayouts,
                       const void* frame, sparks::VmExecution& execution, Array<uint64>& scalars,
                       Array<uint64>& refs, Array<sparks::VmBuffer*>& buffers) noexcept;

    // Sparks 함수 body가 엔진 함수 function(owner가 선언 — IR-D14 재정의면 구현 클래스, 함수 ID는
    // interface 함수 ID)을 재정의할 수 있는지 대조하고 plan을 채운다(44장 33.10절 d-D3 — 클래스
    // 등록의 링크 대조). engineBase는 재정의한 Sparks class의 엔진 기반이다. 대조: function이
    // engineBase 사슬에 있고 owner가 engineBase의 조상(자기 포함)이며, ScriptOverridable 인스턴스
    // 함수이고, descriptor(컴파일한 엔진 서술자 — 형식 22)가 지금 엔진
    // 서술자와 글자로 같고, body의 bank별 매개변수(this Ref 포함)·반환 모양이 변환 모양과 같다.
    // 실패(why에 원인 글자): 대조가 어긋나면 InvalidArgument, 변환이 없는 형식(컨테이너·태그 값·
    // 객체 참조를 담은 struct 매개변수·결과·배열 결과)이면 Unsupported(why가 `parameter 'p'`·
    // `result`·`signature`로 시작한다), 할당 실패는 OutOfMemory다.
    //
    // 사용 예:
    //   ScriptOverridePlan plan(allocator);
    //   if (auto planned = host.PlanOverride(engineBase, owner, functionId, body,
    //                                        bytecode.String(native.descriptor), plan, why);
    //       !planned) { /* 등록 거부 */ }
    Result<void> PlanOverride(TypeId engineBase, TypeId owner, const Guid& function,
                              const sparks::BytecodeFunction& body, StringView descriptor,
                              ScriptOverridePlan& plan, StringBuilderBase& why) noexcept;

    // Sparks 함수 body가 엔진 interface owner의 함수 function을 구현할 수 있는지 대조하고 plan을
    // 채운다(45장 33.11 e-D4 — Sparks 클래스의 interface 항목 링크 대조). PlanOverride와 달리
    // ScriptOverridable을 요구하지 않고(interface 함수는 본디 구현 대상) 함수를 owner에서 찾는다.
    // owner는 interface 타입이고 function은 그 interface가 선언한 인스턴스 함수여야 한다. 그 뒤
    // 서술자·모양 대조와 실패는 PlanOverride와 같다(plan.function·functionOps는 interface 함수 것
    // — 생성 interface thunk가 넘기는 frame 배치다).
    //
    // 사용 예:
    //   if (auto planned = host.PlanInterface(interfaceId, functionId, body,
    //                                         bytecode.String(native.descriptor), plan, why);
    //       !planned) { /* 등록 거부 */ }
    Result<void> PlanInterface(TypeId owner, const Guid& function,
                               const sparks::BytecodeFunction& body, StringView descriptor,
                               ScriptOverridePlan& plan, StringBuilderBase& why) noexcept;

    // 재정의 호출 frame(plan.functionOps 배치 — 생성 대리가 만든 칸)의 인자를 VM 값으로 바꿔
    // bank별로 덧붙인다(44장 d-D6 7행 — FrameArgumentsToVm과 같은 변환, this는 CallSync가 앞에
    // 둔다). 배열은 호출마다 지역이어야 한다(재정의 안 C++ 호출이 다시 재정의로 오는 중첩). 실패와
    // 버퍼 소유는 FrameArgumentsToVm과 같다.
    Result<void> OverrideArgumentsToVm(const ScriptOverridePlan& plan, const void* frame,
                                       sparks::VmExecution& execution, Array<uint64>& scalars,
                                       Array<uint64>& refs,
                                       Array<sparks::VmBuffer*>& buffers) noexcept {
        return FrameArgumentsToVm(plan.function->parameters, plan.functionOps->parameters,
                                  plan.structTypes.View(), plan.structLayouts.View(), frame,
                                  execution, scalars, refs, buffers);
    }

    // CallSync가 돌려준 재정의 반환(synced — 반환된 실행)을 frame의 결과 칸과 실패 칸에 쓴다(44장
    // d-D7 — WriteFunctionResult·WriteOutcome의 역). `Result<T>`의 Sparks `Error` case는 실패 칸의
    // ErrorCode가 된다(정상 결과 — 값 칸은 기본값 그대로). 실패: 반환 모양이 계획과 다르거나 범위
    // 밖 Error 코드·형식에 맞지 않는 버퍼면 CorruptData, 엔진 값으로 담을 수 없는 값(float 범위 밖
    // 성분·대응 없는 enum case 등 — 원인 로그)이나 결과 칸 쓰기 거부는 그 오류, 할당 실패는
    // OutOfMemory다. synced의 버퍼는 빌려 읽기만 한다(호출자가 ReleaseSyncResult로 놓는다).
    //
    // 사용 예:
    //   auto synced = session.CallSync(instance, linked, function, scalars, refs, buffers);
    //   if (synced && synced.Value().call.outcome == sparks::VmOutcome::Returned) {
    //       auto written = host.WriteOverrideResult(plan, synced.Value(), frame);
    //   }
    Result<void> WriteOverrideResult(const ScriptOverridePlan& plan,
                                     const sparks::VmSyncResult& synced, void* frame) noexcept;

    // 값이 없는 스크립트 함수의 동기 결과(returned.call이 Returned)를 엔진 오류로 옮긴다: 돌려준
    // 것이 없거나 `Result<void>` 성공이면 None, 실패면 그 Error의 ErrorCode다. 실패: 그런 모양이
    // 아니거나 범위 밖 Error 코드면 CorruptData다.
    static Result<ErrorCode> VoidOutcome(const sparks::VmSyncResult& synced) noexcept;

    // Sparks 이벤트 `EMIT`의 인자 창(call — OnScriptEventEmitted의 창)을 발행 frame에 쓴다(13장
    // 17.6–17.7절 d2d — 함수 인자와 같은 변환: ReadArgument, 수학 값은 ValuesFromSlots). frame은
    // parameters 배치로 construct된 칸이고 ops는 그 값 연산이다. event는 원인 로그의 이름이다.
    // 실패(원인 로그 뒤): 엔진 값으로 담을 수 없는 값(float 범위 밖 성분 등)은 InvalidArgument,
    // 창이 매개변수 목록과 맞지 않으면(남는 칸 — 손상) CorruptData, 할당 실패는 OutOfMemory다.
    // 실패해도 frame은 construct된 상태라 호출자가 destroy한다.
    Result<void> EventArgumentsFromVm(sparks::VmHostCall& call, StringView event,
                                      Span<const ParameterSchema> parameters,
                                      Span<const RuntimeParameterOps> ops, void* frame) noexcept;

    // 엔진 Event 연결 통지를 받을 곳이다(13장 d1-D3 — ScriptRuntime의 구독 테이블). 비어 있으면
    // 통지를 받기만 한다(구독 없음 — host만 쓰는 시험).
    struct EventLinkSink {
        Result<void> (*connected)(void* context, uint64 publisher,
                                  uint64 binding) noexcept = nullptr;
        void (*disconnected)(void* context, uint64 publisher, uint64 binding) noexcept = nullptr;
        void* context = nullptr;
    };

    void SetEventLinkSink(const EventLinkSink& sink) noexcept {
        eventSink_ = sink;
    }

    // Sparks 이벤트 `EMIT` 통지(OnScriptEventEmitted — 13장 17.6절 d2d)를 받을 곳이다
    // (ScriptRuntime의 instance 이벤트 블록). 결과는 OnScriptEventEmitted와 같다. null이면
    // 아무것도 하지 않는다(None).
    using EventEmitSink = sparks::VmFaultKind (*)(void* context, sparks::VmHostCall& call,
                                                  uint64 publisher,
                                                  const sparks::VmEventKey& key) noexcept;
    void SetEventEmitSink(EventEmitSink sink, void* context) noexcept {
        emitSink_ = sink;
        emitContext_ = context;
    }

    // 가상 호출(CALLV — Sparks `open fn`·`override fn`·Sparks interface 메서드)의 대상을 고를
    // 곳이다(ScriptRuntime 41장 33.8.14 — ScriptRuntime의 클래스 기록 사슬). member는 묶음 이름의
    // 메서드 이름, name은 묶음 이름 전체(`<경로>:Owner.Method` — 원인 로그)다. 결과는
    // ResolveVirtual과 같다. null이면 VirtualFunction 묶기를 거부한다(Unsupported — 조용한 fault
    // 없음).
    using VirtualSink = sparks::VmFaultKind (*)(void* context, sparks::VmHostCall& call,
                                                uint64 receiver, StringView name, StringView member,
                                                sparks::VmVirtualTarget& target) noexcept;
    void SetVirtualSink(VirtualSink sink, void* context) noexcept {
        virtualSink_ = sink;
        virtualContext_ = context;
    }

    // VM 조각 끝 통지(OnFragmentEnded — 18절 e1b)를 받을 곳이다(ScriptRuntime의 Changed 칸 판정).
    // null이면 아무것도 하지 않는다.
    using FragmentEndSink = void (*)(void* context, bool suppressed) noexcept;
    void SetFragmentEndSink(FragmentEndSink sink, void* context) noexcept {
        fragmentSink_ = sink;
        fragmentContext_ = context;
    }

    void OnFragmentEnded(bool suppressed) noexcept override {
        if (fragmentSink_ != nullptr) {
            fragmentSink_(fragmentContext_, suppressed);
        }
    }

    Result<void> OnEventConnected(uint64 publisher, uint64 subscriber, uint64 binding,
                                  const sparks::VmEventKey& key) noexcept override;
    void OnEventDisconnected(uint64 publisher, uint64 subscriber, uint64 binding) noexcept override;
    sparks::VmFaultKind OnScriptEventEmitted(sparks::VmHostCall& call, uint64 publisher,
                                             const sparks::VmEventKey& key) noexcept override;
    // 자기 기기에서 도는 RPC다(58장): 갈래는 Registry의 World 역할로 정하고, 본문이 도는 동안
    // 엔진의 RPC 문맥(RpcContext::Current)을 연다.
    bool RunsRpcHere(uint64 receiver, sparks::BytecodeRpcTarget target) noexcept override;
    bool RpcWaits(uint64 receiver, uint64& root) noexcept override;
    void BeginRpc(uint64 receiver, sparks::BytecodeRpcTarget target) noexcept override;
    void EndRpc() noexcept override;
    bool IsRpcFromNetwork() noexcept override;
    // 엔진이 거부한 요청(CallNative의 RefusedRequestCapture)과 돌지 않은 RPC를 위치마다 한 번
    // Warning으로 알린다(42장 34.3절 ls3-D3, 58장 rp-D1).
    void OnIgnored(const sparks::VmIgnoredSite& site) noexcept override;
    // 새 fault 위치를 범주 `Sparks`에 Error로 알린다(48장 35.4절 lg-D6 — 위치·종류마다 한 번).
    void OnFault(const sparks::VmFault& fault, uint64 instance) noexcept override;
    // 실행을 끝낸 `try` 실패의 새 위치를 범주 `Sparks`에 Warning으로 알린다(lg-D7).
    void OnTryFailed(const sparks::VmFailedTrySite& site) noexcept override;
    // 스크립트 `Log.*`·`Assert` 메시지를 범주 `Sparks` 엔진 로그로 남기고 받는다(48장 35.2절
    // lg-D3 — 수준은 그대로, 메시지는 인자로만, 위치는 모듈 경로·줄·열·함수 이름).
    bool OnScriptLog(const sparks::VmLogSite& site, sparks::VmLogLevel level,
                     StringView message) noexcept override;

    Result<sparks::VmHostBinding> Bind(const sparks::VmBindRequest& request,
                                       StringBuilderBase& reason) noexcept override;
    bool IsAlive(uint64 handle) noexcept override;
    bool IsPendingDestroy(uint64 handle) noexcept override;
    uint64 RandomSeed(uint64 handle) noexcept override;
    bool IsVisible(uint64 handle, uint64 viewer) noexcept override;
    void ReleaseHeld(uint64 handle) noexcept override;
    LoadState WatchLoad(uint64 request, bool take, sparks::VmLoadOutcome& out) noexcept override;
    sparks::VmFaultKind GetContext(sparks::VmHostCall& call) noexcept override;
    sparks::VmFaultKind GetField(sparks::VmHostCall& call, uint64 object) noexcept override;
    sparks::VmFaultKind SetField(sparks::VmHostCall& call, uint64 object) noexcept override;
    sparks::VmFaultKind CallNative(sparks::VmHostCall& call) noexcept override;
    sparks::VmFaultKind MakeLiteral(sparks::VmHostCall& call) noexcept override;
    // VirtualFunction 묶음의 대상을 SetVirtualSink의 sink로 고른다(33.8.14).
    sparks::VmFaultKind ResolveVirtual(sparks::VmHostCall& call, uint64 receiver,
                                       sparks::VmVirtualTarget& target) noexcept override;
    bool IsA(uint64 handle, uint64 type) noexcept override;
    sparks::VmFaultKind InitializeStruct(sparks::VmHostCall& call) noexcept override;
    bool AppendEnumName(uint64 type, uint64 value, StringBuilderBase& out) noexcept override;
    // Tag 범위 번호(22절 a-D1)는 사전 이름, 클래스 이름 번호(23장 g4a-D5)는 그 클래스의 도구
    // 이름이다. 그 밖·테이블과 사전에 없는 번호는 거짓이다.
    bool AppendName(uint64 value, StringBuilderBase& out) noexcept override;
    void OnFieldWritten(uint64 handle, const sparks::VmLinkedModule& module, uint32 classIndex,
                        uint32 field) noexcept override;
    sparks::VmFaultKind OnFieldWriting(uint64 handle) noexcept override;

    // 캡처한 component 초안 쓰기 하나(call — VmSession::DraftWriteCall)를 subobject target에
    // 재생한다(Docs/Design/ScriptRuntime/08-EI2f9.ko.md f9-D5 — subobject 기본값 hook). target은
    // instancing 모드의 공개 전 subobject(PathTarget::Staged) 또는 기록 모드의 Registry 밖
    // subobject(PathTarget::Raw — 31장 32.57절 c5b3-D4)다. SETF와 같은 종류별 변환(단일 값·
    // Optional·수학 미러·struct·컨테이너)을 그 객체 경로에 쓴다 — 상자 분리·setter·통지 없이
    // 제자리, 값 거부도 실패다(기본값은 계약). 계산 속성은 object(그 subobject)에 setter를 바로
    // 부른다 — C++ InitSubobjectDefaults와 같은 자리다(type은 object의 타입이거나 그 기반).
    // 실패: 바로 부를 setter가 없는 계산 속성 Unsupported, 묶음이 Field가 아니면 InvalidArgument,
    // Raw의 non-null 단일 참조·참조 원소·키 값은 로그 없이 Unsupported(기본값은 참조를 담지 못한다
    // — 호출자가 원인을 남긴다. null 단일 참조는 쓸 것이 없어 성공 — 임시 인스턴스의 참조는 null),
    // 변환·쓰기 거부는 원인 로그 뒤 그 오류, 할당 실패 OutOfMemory.
    Result<void> ReplayFieldWrite(sparks::VmHostCall& call, const PathTarget& target,
                                  Object& object, const TypeLease& type) noexcept;

    // 묶음 binding이 TypeId 있는 Type 참조면 그 TypeId, 아니면 빈 값이다(component 초안의 타입 —
    // 08-EI2f9 f9-D4).
    TypeId BoundType(uint64 binding) const noexcept;

    // 묶음 binding을 component 초안(타입 component)의 생성 인자로 재생할 수 있는지다(08-EI2f9
    // f9-D4 — 등록 때 정적으로 거른다). 오류: Field 묶음이 아님 InvalidArgument, 공개 전 객체에
    // 바로 부를 setter가 없는 계산 속성 Unsupported, 필드의 소유
    // 타입이 component 타입이나 그 기반이 아님 TypeMismatch, 타입 조회 오류.
    Result<void> CheckReplayableField(uint64 binding, TypeId component) const noexcept;

    // 초기값 캡처의 component 초안 handle이다(08-EI2f9 f9-D3): generation 0이라 Registry handle이
    // 아니다(IsAlive 거짓) — 같은 index에 같은 값.
    uint64 ComponentDraftHandle(uint32 index) noexcept override;

    // error가 Result 함수 실패 분류(12절 EI2f1 — VM 실패·계약 위반·`Error` case 테이블)에
    // 있는지다(새 ErrorCode를 테이블에 빠뜨리지 않게 시험이 전 범위를 본다).
    static bool KnowsErrorCode(ErrorCode error) noexcept;

    // 지금까지 묶은 수다. 실패한 모듈 추가가 그 모듈의 묶음을 되돌린다(TruncateBindings).
    usize BindingCount() const noexcept {
        return bindings_.Size();
    }

    // 묶음 테이블을 count개로 줄인다(그 뒤에 묶은 것을 버린다 — ScriptRuntime::AddModule 실패).
    void TruncateBindings(usize count) noexcept;

    // begin부터 end 앞까지의 묶음을 비운다(그 번호를 쓰는 코드를 놓을 때). 번호는 묶음을 가리키므로
    // 뒤의 묶음은 옮기지 않고, 끝에 남은 빈 자리만 없앤다.
    void ReleaseBindings(usize begin, usize end) noexcept;

    // module의 Sparks 클래스 TypeId를 아는 클래스로 더한다(링크 전 — 타입 참조가 아직 등록되지 않은
    // Sparks 클래스를 가리켜도 묶는다, 10절). 할당 실패는 OutOfMemory.
    Result<void> AddScriptClasses(const sparks::BytecodeModule& module) noexcept;

    // 아는 Sparks 클래스 수와 그 테이블을 count개로 줄이기(AddModule 실패의 되돌림)다.
    usize ScriptClassCount() const noexcept {
        return scriptClasses_.Size();
    }

    void TruncateScriptClasses(usize count) noexcept;

    // id가 이 runtime이 더한 모듈의 Sparks 클래스 TypeId인지다(등록 전 대상도 받는다 — 10절).
    bool IsScriptClass(Guid id) const noexcept;

    // Sparks struct 상자 멤버(컨테이너·`S?` — Buf 1 slot, 12절 EI2f8e3e2)의 VM 버퍼 ↔ 엔진 상자
    // 변환이다(ScriptRuntime 기록이 채운다 — context는 그 기록). fromVm은 상자를 비우고 buffer(null
    // = 빈 컨테이너·없음)로 채운다(모양이 다르면 원인 로그 뒤 InvalidArgument). toVm은 상자로 새
    // VM 버퍼를 만든다(`S?` 없음은 null — 소유는 호출자).
    struct BoxedMember {
        const void* context = nullptr;
        Result<void> (*fromVm)(const void* context, const sparks::VmBuffer* buffer,
                               void* box) noexcept = nullptr;
        Result<void> (*toVm)(const void* context, const void* box,
                             sparks::VmBuffer*& out) noexcept = nullptr;
    };

    // struct 멤버 하나의 host 배치다(12절 EI2f5b): bank·slot 수와 버퍼 전체 기준 절대 위치.
    // 엔진 struct는 스키마로 세고, Sparks struct는 TYPE 멤버 배치를 그대로 쓴다(AddStructLayout).
    // box는 Sparks struct 상자 멤버의 변환이다(그 밖은 null — Buf 1 slot, 그림은 멤버를 분리한
    // 상자로 옮긴다).
    struct StructMember {
        Guid field{};
        ValueType value{};
        // Optional 멤버의 내부 형식이다(12절 EI2f5e2).
        ValueType element{};
        // ReadOnly 멤버다(VM → 엔진 쓰기에서 건너뛴다 — 12절 EI2f5f).
        bool readOnly = false;
        // 멤버의 Sparks 노출 마커(FieldFlags의 ScriptReadOnly·ScriptWritable 비트 — StructField
        // 묶기가 본다, 10장 g-D4)다.
        uint32 exposure = 0;
        uint8 bank = 0;
        uint8 slots = 0;
        uint16 offset = 0;
        const BoxedMember* box = nullptr;
        // Sparks struct의 `Tag` 멤버(Scalar 1 — 이름 번호, 없음이 없다 — 18장 22.5절 a2-D5)다.
        // 엔진 struct의 tags::Tag 멤버는 `?<n>`(Scalar 2)이라 거짓이다.
        bool plainTag = false;
        // host 값 멤버(Ref 1 — Sparks struct의 `InputAction`·`InputAction?`(Guid 칸), 에셋 `T`·
        // `T?`(소프트 참조 칸 — 25장 29.7절 a2-D2))의 host 값 종류다(23장 27.15절 g5b-D2). 엔진
        // struct 멤버는 None이다(Guid 멤버를 노출하지 않는다).
        ScriptHostValueKind hostValue = ScriptHostValueKind::None;
        // host 값 멤버가 `T?`가 아니라 없음을 받지 않는지다(a2-D5).
        bool hostValueRequired = false;
    };

    // Sparks struct type(런타임 struct — 12절 EI2f8e3d)의 host 배치를 TYPE 배치로 더하고 번호를
    // 돌려준다(StructLayoutIndex가 스키마로 다시 세지 않는다 — VM 버퍼 모양은 TYPE이 정한다).
    // members는 TYPE 멤버 순서의 FieldId·값 형식·ReadOnly·bank·slot 수·절대 위치, slots는 TYPE의
    // bank별 slot 수다. 예:
    //   usize mismatch = 0;
    //   auto layout = host.AddStructLayout(type, members.View(), entry.slots, mismatch);
    // 실패: 멤버 값 형식의 host 형태(bank·slot 수)가 TYPE과 다르거나 위치가 그 bank 범위를 넘거나
    // 다른 멤버와 겹치거나 멤버 slot 합이 slots와 다르면 TypeMismatch(mismatch = 그 멤버 번호 —
    // 합이 다르면 멤버 수), 이미 배치가 있으면 AlreadyExists, 할당 실패는 OutOfMemory.
    Result<usize> AddStructLayout(TypeId type, Span<const StructMember> members,
                                  const uint16 (&slots)[sparks::BytecodeBankCount],
                                  usize& mismatch) noexcept;
    // type의 host 배치를 은퇴시킨다(런타임 struct 해제 — 번호는 남기고 StructLayoutIndex가 더는
    // 찾지 않는다, 같은 TypeId의 재등록은 새 배치를 더한다). 배치가 없으면 아무것도 하지 않는다.
    // 은퇴한 배치는 회수하지 않는다(묶음·그림이 번호를 쥔다 — 재적재마다 늘어나는 몫은 TR 단계에서
    // 정한다). 다른 runtime이 같은 TypeRegistry에 등록한 Sparks struct는 이 host가 스키마로 센다
    // (TYPE은 bank별 선언 순이라 같다 — 여러 runtime의 등록 공유는 EI3 때 정한다).
    void RetireStructLayout(TypeId type) noexcept;
    // type 배치의 기본값 그림이 쥔 분리 상자를 놓는다(상자는 시작 위치의 struct lease를 쥔다 —
    // 런타임 struct 해제 전에 부른다, 12절 EI2f8e3e2). 그림은 다시 만들게 마커를 지운다.
    void ReleaseStructImages(TypeId type) noexcept;
    // type의 지금 배치를 "대체됨"으로 두고 그 번호를 돌려준다(없으면 NoStructLayout — Sparks struct
    // 선언 변경, 29장 32.15절 b4b-D3). 대체된 배치는 타입 조회(StructLayoutIndex)와
    // AddStructLayout의 중복 검사에서 빠지지만 번호로는 계속 쓴다(옛 revision 함수 테이블·그림).
    // 되돌리기는 RestoreStructLayout, 옛 기록을 놓을 때는
    // RetireStructLayoutAt·ReleaseStructImagesAt이다.
    //   const usize old = host.SupersedeStructLayout(pairId);
    //   auto fresh = host.AddStructLayout(pairId, members, slots, mismatch);
    usize SupersedeStructLayout(TypeId type) noexcept;
    // reload 되돌리기: type의 대체되지 않은 배치(새 배치)를 은퇴시키고 그림 상자를 놓은 뒤
    // superseded 번호의 배치를 다시 지금 배치로 둔다(NoStructLayout이면 새 배치만 은퇴).
    void RestoreStructLayout(TypeId type, usize superseded) noexcept;
    // 번호 하나의 배치를 은퇴시킨다·그 기본값 그림 상자를 놓는다(RetireStructLayout·
    // ReleaseStructImages의 번호 판 — 옛 revision 기록을 놓을 때).
    void RetireStructLayoutAt(usize layout) noexcept;
    void ReleaseStructImagesAt(usize layout) noexcept;
    static constexpr usize NoStructLayout = NumericLimits<usize>::Max();

private:
    // 묶음 하나다(VmHostBinding::id가 이 테이블의 번호 — SR-D4). 필드는 ID로 기억하고 쓸 때마다
    // 실제 타입에서 찾는다(파생·객체 밖 필드). 엔진 함수는 묶을 때 찾은 함수 테이블을 주인 lease와
    // 함께 쥔다(엔진 C++ 타입은 reload하지 않고, lease는 runtime이 TypeRegistry보다 먼저 소멸하는
    // 종료 순서와 맞다 — SR-D2).
    struct Binding {
        sparks::BytecodeRefKind kind = sparks::BytecodeRefKind::Type;
        TypeId owner{};
        Guid member{};
        // 필드 값 형식(Field), 함수 flag(NativeFunction).
        ValueType value{};
        uint32 flags = 0;
        // 진단 로그의 표시 이름이다(모듈 문자열 — 모듈은 runtime보다 오래 산다).
        StringView name;
        // 비운 자리인지다(ReleaseBindings).
        bool released = false;
        // Context: 문맥 종류(19.1절 f1-D1).
        ScriptContextKind context = ScriptContextKind::World;
        // NativeFunction: 함수를 찾은 타입의 lease와 그 함수 schema·연산 테이블.
        TypeLease functionOwner;
        const FunctionSchema* function = nullptr;
        const RuntimeFunctionOps* functionOps = nullptr;
        // NativeFunction: generic 함수의 타입 인자 TypeId(첫 ClassRef 인자 — 0이면 generic 아님)와
        // 결과 null 금지 마커(서술자 결과가 `x` — ScriptNonNull)다(19.7절 f2c-D3·D4).
        TypeId typeArgument{};
        bool nonNull = false;
        // NativeBaseFunction: 기반 구현 호출(`base.F(...)` — 44장 33.10절 d-D5)이라 Invoke 대신
        // InvokeBase로 부른다.
        bool baseCall = false;
        // Field: 값이 수학 미러면 그 테이블 항목이다(12절 EI2f4 — 잎 경로로 읽고 쓴다).
        const script_math::MathMirror* mirror = nullptr;
        // Field: 값이 엔진 struct면 그 host 배치 번호다(12절 EI2f5c — 아니면 Max). Optional 필드는
        // 내부(element)의 것이다(EI2f5e).
        uint32 structLayout = NumericLimits<uint32>::Max();
        // Field: Optional 필드의 내부 형식, 컨테이너 필드의 원소(Map은 값) 형식이다(12절
        // EI2f5e·f6).
        ValueType element{};
        // Field: Map 필드의 키 형식과 컨테이너 원소 수 상한이다(12절 EI2f6).
        ValueType key{};
        uint32 maxElements = 0;
        // Field: 계산 속성이다(12절 EI2f7 — member는 FieldId가 아니라 getter FunctionId다, EI3
        // `Changed` 구독이 member를 쓰면 구별한다). getter는 function·functionOps(주인 lease는
        // functionOwner — 선언 클래스), setter는 setter·setterOps(같은 클래스 — 읽기 전용이면
        // null)다.
        bool computed = false;
        const FunctionSchema* setter = nullptr;
        const RuntimeFunctionOps* setterOps = nullptr;
        // Literal·LanguageFunction: 공급자 함수와 그 context, 공급자가 정한 값 번호다(22절 a-D4).
        ScriptLiteralMake make = nullptr;
        ScriptLanguageCall language = nullptr;
        void* provider = nullptr;
        uint64 providerValue = 0;
        // Field: 값이 태그 저장 값이면 그 종류다(script_tags::TagValueKind — 0은 아님, 22.5절
        // a2-D2).
        uint8 tagValue = 0;
    };

    // 엔진 struct 하나의 host 배치다(멤버는 structMembers_[firstMember, +memberCount)). defaults는
    // schema 기본값 그림(images_ 번호 — 첫 NEWS에 만든다, NoImage면 아직)이다.
    struct StructLayout {
        TypeId type{};
        uint32 firstMember = 0;
        uint32 memberCount = 0;
        uint16 slots[sparks::BytecodeBankCount] = {};
        uint32 defaults = NoImage;
        // 기본값 그림 트리가 쥔 상자(imageBoxes_[firstDefaultBox, +defaultBoxCount))다
        // (ReleaseStructImages가 놓는다).
        uint32 firstDefaultBox = 0;
        uint32 defaultBoxCount = 0;
        // 모든 스키마 필드가 배치 멤버인지다(중첩 struct는 LayoutCoversAllMembers가 따로 본다).
        bool complete = false;
        // 해제된 런타임 struct의 배치다(RetireStructLayout — 찾지 않는다).
        bool retired = false;
        // 새 revision에 자리를 내준 배치다(SupersedeStructLayout — 타입으로 찾지 않지만 번호로는
        // 쓴다).
        bool superseded = false;
    };

    // struct 값 그림 하나다(12절 EI2f5b — 기본값 캐시와 필드 읽기의 중간 값): Scalar·Ref slot은
    // imageSlots_[firstSlot, +Scalar 수 + Ref 수), Buf 자식은 imageChildren_[firstChild, +Buf 수).
    struct StructImage {
        uint32 layout = 0;
        uint32 firstSlot = 0;
        uint32 firstChild = 0;
    };

    // 그림의 Buf 자식이다: null, 문자열(imageStrings_ 번호), 중첩 struct(images_ 번호), Text
    // (imageTexts_ 번호 — 19장 23.12절).
    enum class ImageChildKind : uint8 {
        Null,
        String,
        Text,
        Struct,
        // Sparks struct 상자 멤버(imageBoxes_ 번호 — 12절 EI2f8e3e2).
        Box,
        // 엔진 TagSet 멤버(imageSlots_ 번호 — [수, 명시 태그 번호…], 18장 22.5절 EI5a2b).
        TagSet
    };

    // 그림이 쥔 상자 멤버 값이다(멤버를 분리한 상자와 그 변환).
    struct ImageBox {
        UniquePtr<DetachedValue> value;
        const BoxedMember* member = nullptr;
    };

    struct ImageChild {
        ImageChildKind kind = ImageChildKind::Null;
        uint32 index = 0;
    };

    static constexpr uint32 NoImage = NumericLimits<uint32>::Max();
    // 그림 배열 수다(images_·imageSlots_·imageChildren_·imageStrings_·imageBoxes_·imageTexts_ —
    // ImageSizes).
    static constexpr usize ImageArrays = 6;

    // 필드 쓰기 방식 마커다(FieldWriteKind — 생성 setter·읽기 getter가 있는지).
    static constexpr uint8 SetterField = 1;
    static constexpr uint8 GetterField = 2;

    // 상자에 쓸 aggregate 값이다: 수학 성분(엔진 정밀도 — 미러 slot 수) 또는 VM struct
    // 버퍼(모양을 대조한 것)와 그 host 배치 번호(12절 EI2f4·EI2f5c).
    struct AggregateSource {
        const double* math = nullptr;
        const sparks::VmBuffer* structure = nullptr;
        usize layout = 0;
        // Optional 필드다(EI2f5e — 상자 안에서 present면 unset일 때만 Emplace, 아니면 Reset).
        bool optional = false;
        bool present = true;
        // 컨테이너 필드 쓰기와 그 VM 값이다(EI2f6 — 상자 안에서 Clear 뒤 원소마다 넣는다, 모양
        // 대조한 것, null은 빈 컨테이너).
        bool containerWrite = false;
        const sparks::VmBuffer* container = nullptr;
        // 태그 값 쓰기(22.5절 a2-D3 — script_tags::TagValueKind, 0은 아님)와 그 저장 id다(Tag는
        // tags[0] 하나, TagSet은 명시 태그 번호 순).
        uint8 tagWrite = 0;
        Span<const Guid> tags;
    };

    // 창의 bank별 다음 자리다(인자는 bank마다 앞에서부터 — SparksVm 6.2절, 수신자는 Ref 0번).
    struct WindowCursor {
        usize scalar = 0;
        usize ref = 0;
        usize buf = 0;
    };

    // 창의 다음 값을 type의 FieldValue로 옮긴다. 창이 모자라거나 값이 형식에 맞지 않으면 거짓이고,
    // 할당 실패는 call.Fail(OutOfMemory)까지 하고 거짓이다.
    bool ReadArgument(sparks::VmHostCall& call, const ValueType& type, WindowCursor& cursor,
                      FieldValue& out) noexcept;
    // VM 값 하나(type의 bank — Scalar·Ref는 slots, Buf는 buffer)를 FieldValue로 옮긴다
    // (ReadArgument·재정의 결과 공용). 실패: slot 수가 형식과 다르거나 Text 자리에 다른 버퍼면
    // CorruptData, 형식에 맞지 않는 값(원인 로그)은 InvalidArgument, 할당 실패는 OutOfMemory다.
    Result<void> ValueFromVm(const ValueType& type, Span<const uint64> slots,
                             const sparks::VmBuffer* buffer, FieldValue& out) noexcept;
    // 재정의 결과 값 하나(bank의 slots — Buf는 버퍼 포인터 값)를 결과 칸 slot에 쓴다
    // (WriteOverrideResult의 값 부분 — Result·Optional 밖 형식).
    Result<void> WriteOverrideValue(const ScriptOverridePlan& plan, const ValueType& type,
                                    uint8 bank, Span<const uint64> slots, void* slot) noexcept;
    // value(type 형식)를 결과 창 0번에 쓴다(Buf는 새 문자열·Text 버퍼).
    sparks::VmFaultKind WriteResult(sparks::VmHostCall& call, const ValueType& type,
                                    const FieldValue& value) noexcept;
    // Buf 값(type이 Utf8String·Text)의 새 버퍼다. value가 null이면 0 값(빈 문자열·null Text)이다.
    Result<sparks::VmBuffer*> BufferOfValue(sparks::VmExecution& execution, const ValueType& type,
                                            const FieldValue* value) noexcept;
    // BufferOfValue 실패의 결과다: OutOfMemory는 call.Fail 뒤 None, 그 밖은 계약 위반이다.
    static sparks::VmFaultKind BufferFault(sparks::VmHostCall& call, ErrorCode error) noexcept;
    // World 파괴 지연 대상인지다(query가 없으면 거짓).
    bool IsPendingDestroy(ObjectHandle object) const noexcept;
    // 파괴 대기 object가 파괴 대기인 other(VM handle — 0이면 거짓)와 같은 수명 묶음인지다.
    bool SharesPendingBundle(ObjectHandle object, uint64 other) noexcept;
    // VM 밖으로 나가는 참조 handle을 지금 host 호출의 관찰 문맥으로 본다(b2-D7 — 숨은 객체는
    // null로 넘긴다).
    bool Observable(uint64 handle) noexcept {
        return IsVisible(handle, observeViewer_);
    }

    // host 호출 동안 관찰 문맥을 둔다(끝나면 앞 값으로 되돌린다).
    struct ObserveScope {
        ObserveScope(ScriptHost& owner, const sparks::VmHostCall& call) noexcept
            : host(owner), viewer(owner.observeViewer_) {
            owner.observeViewer_ = call.Viewer();
        }

        ~ObserveScope() noexcept {
            host.observeViewer_ = viewer;
        }

        ObserveScope(const ObserveScope&) = delete;
        ObserveScope& operator=(const ObserveScope&) = delete;

        ScriptHost& host;
        uint64 viewer;
    };
    // 감시 Field 참조(request.changed)의 Changed 소스를 묶는다(18절 e1-D2): out.id의 필드 묶음이
    // 통지 대상이어야 한다(저장 필드는 fieldFlags의 Notify, 계산 속성은 getter Notify). 대상마다
    // 소스 하나(처음 묶은 참조 이름이 정규 key)이고 out.changes·out.eventKey를 채운다.
    // 엔진 Event 참조를 host 정의 이벤트 event(번호)로 묶는다(15장 19.14절 f3e-D1 — 서술자 대조,
    // 같은 정의는 묶음 하나).
    // 안정 ID 없는 Event 참조를 이름으로 언어 이벤트에 묶는다(c3-D3 — 없으면 사유와 함께 거부).
    Result<sparks::VmHostBinding> BindLanguageEvent(const sparks::VmBindRequest& request,
                                                    StringBuilderBase& reason) noexcept;
    Result<sparks::VmHostBinding> BindHostEvent(const sparks::VmBindRequest& request, usize event,
                                                StringBuilderBase& reason) noexcept;
    Result<void> BindChanged(const sparks::VmBindRequest& request, uint32 fieldFlags,
                             sparks::VmHostBinding& out, StringBuilderBase& reason) noexcept;
    // 계산 속성 Field 참조를 getter·setter FunctionId로 묶는다(12절 EI2f7 — 모양·형식·서술자 대조).
    Result<void> BindComputed(const sparks::VmBindRequest& request, Binding& binding,
                              sparks::VmHostBinding& out, StringBuilderBase& reason) noexcept;
    // 계산 속성 GETF(getter 호출)·SETF(setter 호출)다(12절 EI2f7).
    sparks::VmFaultKind GetComputedField(sparks::VmHostCall& call, const Binding& binding,
                                         ObjectHandle object) noexcept;
    sparks::VmFaultKind SetComputedField(sparks::VmHostCall& call, const Binding& binding,
                                         ObjectHandle object) noexcept;
    // 계산 속성의 생성 인자를 재생한다(ReplayFieldWrite — setter를 공개 전 object에 부른다).
    Result<void> ReplayComputedWrite(sparks::VmHostCall& call, const Binding& binding,
                                     Object& object, const TypeLease& type) noexcept;
    // 엔진 함수 호출을 준비하고 창(cursor부터)의 인자를 넣는다. 실패는 fault 또는 call 실패로
    // 알린다.
    sparks::VmFaultKind PrepareFromWindow(sparks::VmHostCall& call, const Binding& binding,
                                          FunctionCall& invocation, WindowCursor& cursor) noexcept;
    // 엔진 함수 호출을 준비하고 창(cursor부터)의 인자를 넣어 self로 부른다(CallNative·계산
    // 속성 공용). 실패는 fault 또는 call 실패로 알린다.
    sparks::VmFaultKind InvokeFromWindow(sparks::VmHostCall& call, const Binding& binding,
                                         FunctionCall& invocation, ObjectHandle self,
                                         WindowCursor& cursor) noexcept;
    // 부른 엔진 함수의 결과(Result면 성공 값 또는 `Error` case)를 창에 쓴다(CallNative·getter
    // 공용).
    sparks::VmFaultKind WriteFunctionResult(sparks::VmHostCall& call, const Binding& binding,
                                            FunctionCall& invocation) noexcept;
    // Result 반환의 결과를 창에 쓴다(12절 EI2f1 — code 0 성공(value가 값, null이면 0 값), 아니면
    // `Error` case + 1). valueSlots가 있으면 value 대신 그 VM slot들(SlotsOf(type)개 — 수학 미러
    // 결과, EI2f4)이 값이다.
    sparks::VmFaultKind WriteOutcome(sparks::VmHostCall& call, const ValueType& type, uint64 code,
                                     const FieldValue* value,
                                     const uint64* valueSlots = nullptr) noexcept;
    // 엔진 함수의 실패 코드를 Sparks `Error` case + 1로 바꾼다(같은 이름이 없으면 InvalidArgument와
    // 원인 경고).
    uint64 ErrorCaseCode(const Binding& binding, ErrorCode error) noexcept;
    // mirror의 잎 멤버 FieldId 테이블(slot마다 MaxLeafDepth개 — 두 번째가 0이면 한 단계)이다.
    // 미러마다 처음 한 번 struct 스키마에서 이름으로 찾아 캐시한다(12절 EI2f4). 스키마에 잎이
    // 없으면 NotFound다.
    Result<const Guid*> MathLeafIds(const script_math::MathMirror& mirror) noexcept;
    // object의 수학 미러 필드(binding)를 잎마다 경로로 읽어 out(slot 수만큼 — VM 순서 f64)에 둔다.
    Result<void> ReadMathField(ObjectHandle object, const Binding& binding, double* out) noexcept;
    // target(게시된 객체 또는 staged 객체) 필드 field의 쓰기 방식(SetterField·GetterField
    // 마커)이다. 객체 밖 필드는 Unsupported다.
    Result<uint8> FieldWriteKind(const PathTarget& target, Guid field) noexcept;
    // source를 target의 aggregate 필드(binding)에 넣는다: 게시된 객체는 필드를 상자로 분리해 모든
    // 멤버를 쓴 뒤 setter면 setter 한 번, 아니면 자리 교환과 통지 한 번(12절 EI2f4·EI2f5c — 값
    // 거부는 B33 경고), staged 객체(EI2f9 재생)는 제자리에 바로 쓴다(값 거부도 실패).
    sparks::VmFaultKind CommitAggregate(sparks::VmHostCall& call, const Binding& binding,
                                        const PathTarget& target, bool setter,
                                        const AggregateSource& source) noexcept;
    // source를 target(상자 또는 staged 객체 — 경로 첫 단계가 필드)의 필드(binding)에 쓴다(Optional
    // Reset·Emplace와 멤버·원소 — CommitAggregate의 본체).
    Result<void> WriteAggregate(const PathTarget& target, const Binding& binding,
                                const AggregateSource& source) noexcept;
    // 생성 쓰기 대상인지다: staged 객체(EI2f9 재생)와 Registry 밖 객체(Raw — 기록 모드 기본값,
    // 31장 32.57절 c5b3-D4)는 생존 검사·통지·setter 없이 제자리에 쓰고 값 거부도 실패다.
    static bool IsConstructionTarget(const PathTarget& target) noexcept;
    // 단일 값·종류별 변환 쓰기다(SetField·ReplayFieldWrite 공용 — target은 게시된 객체 또는 생성
    // 쓰기 대상).
    sparks::VmFaultKind WriteField(sparks::VmHostCall& call, const Binding& binding,
                                   const PathTarget& target) noexcept;
    // VM struct 버퍼 value(layout 배치)가 그 배치와 같은 모양인지다(null 아님·kind Struct·구역 크기
    // — 중첩 struct 자식도 재귀로, 12절 EI2f5 버퍼 모양 대조).
    bool StructShapeMatches(const sparks::VmBuffer* value, usize layout) noexcept;
    // target의 steps[0, depth) 아래 struct(layout)의 멤버를 value에서 모두 쓴다(중첩 struct는
    // 재귀). defaults면 객체 참조 멤버는 null만 받고 쓰지 않는다(WriteStructDefaults).
    Result<void> WriteStructMembers(const PathTarget& target, PathStep* steps, usize depth,
                                    usize layout, const sparks::VmBuffer& value,
                                    bool defaults = false) noexcept;
    // WriteStructValue·WriteStructDefaults의 본체다(새 단계 배열 — 중첩 수 writeNesting_ 방어).
    Result<void> WriteStructNested(const PathTarget& target, usize layout,
                                   const sparks::VmBuffer& value, bool defaults) noexcept;
    // 컨테이너 필드 읽기·쓰기다(12절 EI2f6a — 원소마다 경로, 쓰기는 상자 안 Clear + 넣기).
    sparks::VmFaultKind GetContainerField(sparks::VmHostCall& call, const Binding& binding,
                                          ObjectHandle object) noexcept;
    sparks::VmFaultKind SetContainerField(sparks::VmHostCall& call, const Binding& binding,
                                          const PathTarget& target) noexcept;
    // target의 path(원소·값 하나 — 배열 원소 index 또는 Map·Set key 단계) 값을 type 원소 slot으로
    // 읽는다(Buf 원소는 만든 버퍼를 children에 담고 그 비트를 slot에 둔다 — 호출자가 놓는다).
    Result<void> ReadElement(sparks::VmExecution& execution, const PathTarget& target,
                             PropertyPath path, const ValueType& type, uint32 layout, uint64* slots,
                             Array<sparks::VmBuffer*>& children) noexcept;
    // VM 단일 값 원소 slot(type — 수·enum·Soft·약한 참조·문자열)을 FieldValue로 옮긴다(VM이 만들 수
    // 없는 값은 원인 로그 뒤 TypeMismatch).
    Result<void> ElementValue(const ValueType& type, const uint64* slots, FieldValue& out) noexcept;
    // VM 원소 slot(type)을 target의 path(배열 원소·Map 값 — 이미 있는 자리)에 쓴다.
    Result<void> WriteElement(const PathTarget& target, PropertyPath path, const ValueType& type,
                              uint32 layout, const uint64* slots) noexcept;
    // Registry 컨테이너(강한 참조·참조 struct 원소) 필드에 VM 값을 쓴다(12절 EI2f6b — 미리 검증 뒤
    // 통지 묶음 안 객체 경로로 Clear·넣기).
    sparks::VmFaultKind WriteRegistryContainer(sparks::VmHostCall& call, const Binding& binding,
                                               const PathTarget& target,
                                               const sparks::VmBuffer* value) noexcept;
    // VM 컨테이너 값(null은 빈 컨테이너)을 상자 안 컨테이너 필드(binding)에 넣는다(Clear 뒤
    // 원소마다).
    Result<void> FillContainer(const PathTarget& box, const Binding& binding,
                               const sparks::VmBuffer* value) noexcept;
    // Optional 필드 읽기·쓰기다(12절 EI2f5e — 단일 값 내부는 FieldValue::present, 수학 미러·struct
    // 내부는 PathIsOptionalSet·CommitAggregate의 Emplace·Reset).
    sparks::VmFaultKind GetOptionalField(sparks::VmHostCall& call, const Binding& binding,
                                         ObjectHandle object) noexcept;
    sparks::VmFaultKind SetOptionalField(sparks::VmHostCall& call, const Binding& binding,
                                         const PathTarget& target) noexcept;
    // 창의 다음 단일 값 Optional(element 내부)을 FieldValue(kind 내부·present)로 옮긴다. 마커가
    // 0·1 밖이거나 0이 아닌 slot을 단 없음이면 원인 로그 뒤 거짓이다.
    bool ReadOptionalArgument(sparks::VmHostCall& call, const ValueType& element,
                              WindowCursor& cursor, FieldValue& out) noexcept;
    // 단일 값 Optional 하나(문자열 내부는 buffer — null이 없음, 그 밖은 slots [있음, 내부])를
    // FieldValue로 옮긴다(ReadOptionalArgument·재정의 결과 공용). 실패: slot 수가 다르면
    // CorruptData, 표지가 VM이 만드는 값이 아니거나 내부가 형식에 맞지 않으면(원인 로그)
    // InvalidArgument, 할당 실패는 OutOfMemory다.
    Result<void> OptionalFromVm(const ValueType& element, Span<const uint64> slots,
                                const sparks::VmBuffer* buffer, FieldValue& out) noexcept;
    // 단일 값 Optional value(element 내부)를 결과 창 0번에 쓴다(없음은 0 slot·null).
    sparks::VmFaultKind WriteOptionalResult(sparks::VmHostCall& call, const ValueType& element,
                                            const FieldValue& value) noexcept;
    // Optional의 없음을 결과 창 0번에 쓴다(건너뛴 호출 — B12).
    sparks::VmFaultKind WriteOptionalZero(sparks::VmHostCall& call,
                                          const ValueType& element) noexcept;
    // object의 struct 필드(binding — Optional이면 set일 때)를 읽어 새 struct 버퍼로 만든다(참조
    // 하나). 실패는 원인 로그 뒤 Failure, 할당 실패는 call.Fail 뒤 null(Success)이다.
    Result<sparks::VmBuffer*> StructFieldBuffer(sparks::VmHostCall& call, const Binding& binding,
                                                ObjectHandle object) noexcept;
    // layout(중첩 struct 포함)에 강한 참조(ObjectRef) 멤버가 있는지다(12절 EI2f5f).
    bool LayoutHasStrongReference(usize layout) noexcept;
    // PlanOverride·PlanInterface의 공통 대조다(찾은 엔진 함수 function·ops와 그 owner lease):
    // 매개변수·결과 변환 모양, 서술자 글자, body의 bank별 모양을 보고 plan을 채운다(실패는
    // PlanOverride와 같다).
    Result<void> PlanShape(const FunctionSchema& function, const RuntimeFunctionOps& ops,
                           TypeLease owner, const sparks::BytecodeFunction& body,
                           StringView descriptor, ScriptOverridePlan& plan,
                           StringBuilderBase& why) noexcept;
    // 엔진 매개변수 하나의 서술자 글자를 expected에 붙인다(first면 앞 쉼표 없이). 함수 매개변수와
    // 엔진 Event 인자가 같은 형식 테이블을 쓴다(13장 d1b2 — Optional은 단일 값 내부, 강한 참조
    // struct· 컨테이너는 아직 없음). 받지 않는 형식이면 why에 원인 글자를 두고 거짓이다.
    bool AppendParameterLetter(const ParameterSchema& parameter, bool first,
                               StringBuilderBase& expected, const char*& why) noexcept;
    // 엔진 함수 schema의 Sparks 서술자(SparksVm 6.1절 — 인스턴스 함수는 수신자 `x` 먼저)를
    // expected에 쓰고 결과 글자가 시작하는 byte 위치를 돌려준다. firstParameter는 서술자에 넣지
    // 않는 앞 매개변수 수다(generic 함수의 타입 인자 — 19.7절 f2c-D3). 엔진 호출 묶기(Bind)와
    // 재정의 링크 대조(PlanOverride — 44장 33.10.2 d-D3 (c))가 같은 글자를 쓴다. 받지 않는 형식이면
    // refusal에 원인 글자를 두고 그 오류(Unsupported)이고, 글자 쓰기 실패는 refusal이 null인 그
    // 오류다.
    Result<usize> EngineDescriptor(const FunctionSchema& schema, const RuntimeFunctionOps& ops,
                                   usize firstParameter, StringBuilderBase& expected,
                                   const char*& refusal) noexcept;
    // value의 모든 멤버를 쓰기 전에 검증한다: 참조는 살아 있으면 멤버 기대 클래스인지, 그 밖은 엔진
    // 형식으로 바꿀 수 있는지(아니면 원인 로그 뒤 TypeMismatch — 12절 EI2f5f).
    Result<void> CheckStructReferences(usize layout, const sparks::VmBuffer& value) noexcept;
    // 강한 참조를 담은 struct 값을 통지 묶음 하나 안에서 멤버마다 쓴다(12절 EI2f5f).
    sparks::VmFaultKind WriteReferenceStruct(sparks::VmHostCall& call, const Binding& binding,
                                             const PathTarget& target,
                                             const sparks::VmBuffer& value) noexcept;
    // 창 Buf 0번의 struct 값을 object의 struct 필드(binding)에 쓴다(12절 EI2f5c — 같은 값 판정 없이
    // aggregate 쓰기, 강한 참조를 담은 struct는 상자 분리가 거부한다 — f5f).
    sparks::VmFaultKind WriteStructField(sparks::VmHostCall& call, const Binding& binding,
                                         const PathTarget& target) noexcept;
    // 창 Scalar 0번부터의 수학 값을 object의 필드(binding)에 쓴다(일반 필드는 같은 값이면 아무것도
    // 하지 않는다, 모든 잎을 상자 하나에 쓴 뒤 setter 필드는 setter 한 번, 아니면 자리 교환과 통지
    // 한 번 — 12절 EI2f4).
    sparks::VmFaultKind WriteMathField(sparks::VmHostCall& call, const Binding& binding,
                                       const PathTarget& target) noexcept;
    // layout의 멤버 field다(배치에 없으면 null).
    const StructMember* FindStructMember(usize layout, Guid field) const noexcept;
    // target의 steps[0, depth) 아래 struct 값(layout)을 읽어 그림 하나를 만들고 그 번호를
    // 돌려준다(멤버는 경로로 읽는다 — 중첩 struct는 재귀, steps는 깊이만큼 쓴다).
    Result<uint32> BuildImage(const PathTarget& target, PathStep* steps, usize depth,
                              usize layout) noexcept;
    // 그림 image를 VM struct 버퍼로 만든다(자식 버퍼 포함 — 실패하면 만든 것을 놓는다).
    Result<sparks::VmBuffer*> MaterializeImage(sparks::VmExecution& execution,
                                               uint32 image) noexcept;
    // 그림 image의 Buf 자식 index를 VM 버퍼로 만든다(null 자식이면 null).
    Result<sparks::VmBuffer*> MaterializeChild(sparks::VmExecution& execution, uint32 image,
                                               uint32 index) noexcept;
    // layout의 schema 기본값 그림 번호다(처음이면 기본 생성한 struct 값에서 만들어 캐시한다).
    Result<uint32> DefaultImage(usize layout) noexcept;
    // 엔진 struct 인자 index에 VM struct 값을 넣는다(모양 대조 → 칸에 멤버 경로 쓰기 — 12절
    // EI2f5d).
    sparks::VmFaultKind SetStructArgument(sparks::VmHostCall& call, const Binding& binding,
                                          FunctionCall& invocation, usize index,
                                          const sparks::VmBuffer* value) noexcept;
    // 엔진 struct 반환 칸을 VM struct 버퍼로 만든다(참조 하나). 형식·읽기 실패는 원인 로그 뒤
    // Failure, 할당 실패는 call.Fail 뒤 null(Success)이다.
    Result<sparks::VmBuffer*> StructResultBuffer(sparks::VmHostCall& call, const Binding& binding,
                                                 const FunctionCall& invocation) noexcept;
    // 엔진 struct 값(slot — lease 형식, layout 배치)을 VM struct 버퍼로 만든다(StructResultBuffer와
    // 같은 결과 규칙).
    Result<sparks::VmBuffer*> StructBufferAt(sparks::VmHostCall& call, const Binding& binding,
                                             const TypeLease& lease, const void* slot,
                                             usize layout) noexcept;
    // 엔진 Optional<struct> 반환을 VM 결과 버퍼 칸에 쓴다(27장 31.1절 i-D5): 값이 없으면 null,
    // 있으면 StructResultBuffer와 같은 그림 경로다. 형식 불일치는 원인 로그 뒤 계약 위반이다.
    sparks::VmFaultKind WriteOptionalStructResult(sparks::VmHostCall& call, const Binding& binding,
                                                  const FunctionCall& invocation) noexcept;
    // 엔진 Optional<수학 값> 반환을 Scalar 칸 [있음, 성분…]에 쓴다(27장 31.5절). 형식 불일치와
    // 유한하지 않은 성분은 원인 로그 뒤 계약 위반이다.
    sparks::VmFaultKind WriteOptionalMathResult(sparks::VmHostCall& call, const Binding& binding,
                                                const FunctionCall& invocation) noexcept;
    // 엔진 Array 반환을 VM 배열로 결과 버퍼 칸에 쓴다(27장 31.4절 i3-D3). 변환 실패는 원인 로그
    // 뒤 계약 위반, 할당 실패는 call.Fail이다.
    sparks::VmFaultKind WriteArrayResult(sparks::VmHostCall& call, const Binding& binding,
                                         const FunctionCall& invocation) noexcept;
    // VM 배열 value(null은 빈 배열)를 값 Array 매개변수 index의 칸에 원소마다 쓴다(27장 31.6절).
    // 모양이 다르거나 원소를 바꿀 수 없으면 원인 로그 뒤 계약 위반, 할당 실패는 call.Fail이다.
    sparks::VmFaultKind SetArrayArgument(sparks::VmHostCall& call, const Binding& binding,
                                         FunctionCall& invocation, usize index,
                                         const sparks::VmBuffer* value) noexcept;
    // value(null은 빈 컨테이너)의 종류·원소 배치·문자열과 struct 원소의 모양이 엔진 컨테이너와
    // 같은지다. kind는 Array·Map·Set, key는 Map만 보고, layout은 element가 엔진 struct일 때의
    // 배치다.
    bool ContainerShapeMatches(ValueKind kind, const ValueType& key, const ValueType& element,
                               usize layout, const sparks::VmBuffer* value) noexcept;
    // 원소 형식 element의 빈 VM 배열을 결과 버퍼 칸에 쓴다(건너뛴 호출의 0 값 — i3-D3).
    sparks::VmFaultKind WriteEmptyArray(sparks::VmHostCall& call,
                                        const ValueType& element) noexcept;
    // 단일 값 원소 value(형식 type — 수·enum·Soft·클래스·참조·문자열)를 VM 원소 slot으로
    // 바꾼다(컨테이너 필드 읽기와 Array 결과가 같이 쓴다 — 만든 문자열 버퍼는 children에 둔다).
    Result<void> ElementValueSlots(sparks::VmExecution& execution, const ValueType& type,
                                   const FieldValue& value, uint64* slots,
                                   Array<sparks::VmBuffer*>& children) noexcept;
    // 그림 배열을 sizes(images·slots·children·strings 크기)로 되돌린다(임시 그림을 지운다).
    void TruncateImages(const usize (&sizes)[ImageArrays]) noexcept;
    // Sparks struct 상자 멤버 하나를 VM 자식(null = 빈 컨테이너·없음)으로 바꾼다(12절 EI2f8e3e2).
    // 상자는 source(그 멤버를 담은 struct 타입의 임시 기본 값)에서 분리한다 — 대상의 옛 값을
    // 복사하지 않는다(붙이기는 같은 멤버 FieldSchema만 본다).
    Result<void> WriteBoxedMember(const PathTarget& target, PropertyPath path,
                                  const PathTarget& source, const StructMember& member,
                                  const sparks::VmBuffer* child) noexcept;
    // type의 0 값을 결과 창 0번에 쓴다(건너뛴 호출 — SparksBinding B12).
    sparks::VmFaultKind WriteZero(sparks::VmHostCall& call, const ValueType& type) noexcept;
    // 관찰하는 편집 호출 구간(EditorScriptScope)이면 바꿀 객체를 알린다. 막혔으면 EditRefused다.
    sparks::VmFaultKind NoteEditorWrite(ObjectHandle object) noexcept;
    // 부른 엔진 함수가 막힌 변경을 했으면 EditRefused, 아니면 None이다.
    sparks::VmFaultKind EditorRefusal() const noexcept;
    // 엔진 오류를 host 반환으로 바꾸고 원인을 남긴다: 할당 실패는 call.Fail(OutOfMemory), 그 밖은
    // 원인 오류 로그(멤버 이름·연산·오류 코드) 뒤 ContractViolation이다(조용히 넘기지 않는다).
    sparks::VmFaultKind Fault(sparks::VmHostCall& call, const Binding& binding,
                              const char* operation, ErrorCode error) noexcept;

    // Literal·LanguageFunction 참조를 공급자 테이블(내장 Tag 먼저)로 묶는다(22절 a-D4·a-D5 —
    // ScriptHostLiterals.cpp). 거부는 reason("'이름': 사유")과 오류다.
    Result<sparks::VmHostBinding> BindLiteral(const sparks::VmBindRequest& request,
                                              StringBuilderBase& reason) noexcept;
    Result<sparks::VmHostBinding> BindLanguageFunction(const sparks::VmBindRequest& request,
                                                       StringBuilderBase& reason) noexcept;
    // 내장 Tag·Text 공급자(ScriptHostTags.cpp·ScriptHostTexts.cpp)다: name이 내장 이름이면 그
    // 함수를 채우고 참이다.
    static bool BuiltinLiteral(StringView kind, ScriptLiteralBind& bind,
                               ScriptLiteralMake& make) noexcept;
    static bool BuiltinLanguageFunction(StringView name, ScriptLanguageBind& bind,
                                        ScriptLanguageCall& call) noexcept;

    // `LoadRequest.Progress`다: 요청의 종류가 진행률을 답한다(ScriptHostValueOps::progress).
    static Result<uint64> BindRequestProgress(void* context, StringView name, StringView descriptor,
                                              TypeId typeArgument,
                                              StringBuilderBase& reason) noexcept;
    static sparks::VmFaultKind CallRequestProgress(void* context, uint64 value,
                                                   sparks::VmHostCall& call) noexcept;

    // ---- 내장 Text 공급자(23.2절 b-D7·b-D8 — ScriptHostTexts.cpp) ----
    static Result<ScriptLiteralValue> BindLocLiteral(void* context,
                                                     const ScriptLiteralRequest& request,
                                                     StringBuilderBase& reason) noexcept;
    static sparks::VmFaultKind MakeLocLiteral(void* context, uint64 value,
                                              sparks::VmHostCall& call) noexcept;
    // 내장 Text 함수의 이름인지다(`Text.Find`·`Text.ToUpper`·`Text.ToLower`).
    static bool IsTextFunction(StringView name) noexcept;
    static Result<uint64> BindTextFunction(void* context, StringView name, StringView descriptor,
                                           TypeId typeArgument, StringBuilderBase& reason) noexcept;
    static sparks::VmFaultKind CallTextFunction(void* context, uint64 value,
                                                sparks::VmHostCall& call) noexcept;
    // 키·원문의 패턴 번호다(같은 쌍은 있는 것, 키의 원문이 바뀌면 새 패턴 — 키 색인은 새 것을
    // 가리킨다). 실패는 reason과 오류다.
    Result<uint32> LocPatternOf(StringView key, StringView source,
                                StringBuilderBase& reason) noexcept;

    // ---- 엔진 태그 값(22.5절 EI5a2 — ScriptHostTagValues.cpp) ----
    // 태그 값을 쓰는 묶음의 준비다: 사전과 저장 struct 멤버 FieldId(Tag::id·TagSet::tags)를
    // 확인한다. 실패는 why(사유)와 오류다(사전 없음 WrongContext, 타입 미등록 NotFound).
    Result<void> PrepareTagValues(const char*& why) noexcept;
    // struct 태그 멤버 값을 옮기기 전의 PrepareTagValues다(실패는 원인 Error 로그).
    Result<void> EnsureTagValues() noexcept;
    // source의 경로 steps[0, count)에 있는 태그 저장 값을 읽고 쓴다(steps는 MaxPropertyPathSteps
    // 칸 — 뒤 두 칸을 멤버 단계로 쓴다).
    Result<Guid> ReadTagAt(const PathTarget& source, PathStep* steps, usize count) noexcept;
    // source의 경로 steps[0, depth + 1)(수학 미러 값 struct 멤버)의 성분을 "경로 + 미러 잎"으로
    // 읽고 쓴다(steps는 MaxPropertyPathSteps 칸 — 뒤 MaxLeafDepth 칸을 잎 단계로 쓴다, 좁은 미러는
    // float로 쓴다 — 23장 27.3절).
    Result<void> ReadMathAt(const PathTarget& source, PathStep* steps, usize depth,
                            const script_math::MathMirror& mirror, double* values) noexcept;
    Result<void> WriteMathAt(const PathTarget& target, PathStep* steps, usize depth,
                             const script_math::MathMirror& mirror, const double* values) noexcept;
    Result<void> ReadTagSetAt(const PathTarget& source, PathStep* steps, usize count,
                              Array<Guid>& out) noexcept;
    Result<void> WriteTagAt(const PathTarget& target, PathStep* steps, usize count,
                            Guid id) noexcept;
    Result<void> WriteTagSetAt(const PathTarget& target, PathStep* steps, usize count,
                               Span<const Guid> ids) noexcept;
    // 컨테이너 원소 `Tag`(Scalar 1 — 이름 번호, 없음이 없다)를 path(원소 단계·Map 키)에서 읽고
    // 쓴다. 빈·모르는 저장 id와 사전 밖 번호는 계약 위반이다(원인 로그 — TypeMismatch).
    Result<void> ReadTagElement(const PathTarget& source, PropertyPath path, uint64& slot) noexcept;
    Result<void> WriteTagElement(const PathTarget& target, PropertyPath path, uint64 slot) noexcept;
    // 태그 값 필드 읽기·쓰기(GETF·SETF — 쓰기는 상자 하나에 쓴 뒤 setter 한 번 또는 자리 교환,
    // 수학 미러와 같은 CommitAggregate)다.
    sparks::VmFaultKind GetTagField(sparks::VmHostCall& call, const Binding& binding,
                                    ObjectHandle object) noexcept;
    sparks::VmFaultKind WriteTagField(sparks::VmHostCall& call, const Binding& binding,
                                      const PathTarget& target) noexcept;
    // native 인자 index(태그 값)를 창에서 칸(Prepare가 기본값으로 만든 struct)에 쓰고, 결과 칸의
    // 태그 값을 결과 창 0번에 쓴다.
    sparks::VmFaultKind SetTagArgument(sparks::VmHostCall& call, const Binding& binding,
                                       FunctionCall& invocation, usize index,
                                       WindowCursor& cursor) noexcept;
    sparks::VmFaultKind WriteTagResult(sparks::VmHostCall& call, const Binding& binding,
                                       const FunctionCall& invocation) noexcept;

    Allocator* allocator_;
    ObjectRegistry* registry_;
    ObjectAccessContext access_;
    // 문맥 종류별 객체와, 비어 있음을 이미 알렸는지다(종류마다 Error 한 번).
    ObjectHandle contexts_[static_cast<usize>(ScriptContextKind::Count)] = {};
    bool contextMissingReported_[static_cast<usize>(ScriptContextKind::Count)] = {};
    PendingDestroyQuery pendingQuery_ = nullptr;
    void* pendingContext_ = nullptr;
    LifetimeBundleQuery bundleQuery_ = nullptr;
    void* bundleContext_ = nullptr;
    StartWaitQuery startWaitQuery_ = nullptr;
    void* startWaitContext_ = nullptr;
    // 도는 RPC의 엔진 문맥이다(BeginRpc–EndRpc). 문맥은 만든 자리의 주소를 스레드가 가리켜 옮길 수
    // 없으므로 자리에 바로 만든다.
    alignas(detail::RpcScope) unsigned char rpcScope_[sizeof(detail::RpcScope)];
    detail::RpcScope* openRpc_ = nullptr;
    RandomSeedQuery seedQuery_ = nullptr;
    void* seedContext_ = nullptr;
    uint64 observeViewer_ = 0;
    FieldWriteSink writeSink_ = nullptr;
    void* writeContext_ = nullptr;
    Array<Binding> bindings_;
    // 이 runtime이 더한 모듈의 Sparks 클래스 TypeId(타입 참조 묶기 — 10절).
    Array<Guid> scriptClasses_;
    // 수학 미러 잎 FieldId 캐시(미러 순번 × MaxMathSlots × MaxLeafDepth — 처음 쓸 때 만든다)와
    // 미러별 채움 bit다(12절 EI2f4).
    Array<Guid> mathLeaves_;
    uint32 mathResolved_ = 0;
    // 엔진 struct 배치와 값 그림(12절 EI2f5b — 기본값 그림은 runtime 수명 캐시).
    Array<StructLayout> structLayouts_;
    Array<StructMember> structMembers_;
    Array<StructImage> images_;
    Array<uint64> imageSlots_;
    Array<ImageChild> imageChildren_;
    Array<String> imageStrings_;
    // 그림의 Text 멤버 값이다(보일 글자가 있는 것만 — 빈 Text는 null 자식).
    Array<Text> imageTexts_;
    Array<ImageBox> imageBoxes_;
    // 묶은 엔진 Event(13장 d1-D2 — id = 번호 + 1)와 연결 통지를 받을 곳이다.
    Array<UniquePtr<EventBinding>> eventBindings_;
    // host 정의 이벤트(15장 19.14절 f3e-D1)다. binding은 묶은 엔진 Event id(0이면 아직 없음)다.
    struct HostEvent {
        explicit HostEvent(Allocator& allocator) noexcept : name(allocator), parameters(allocator) {
        }

        TypeId owner{};
        Guid id{};
        String name;
        Array<ScriptHostEventParameter> parameters;
        uint64 binding = 0;
    };
    Array<HostEvent> hostEvents_;
    // host 정의 엔진 함수(25장 29.18절 b-D6)다.
    struct HostFunction {
        explicit HostFunction(Allocator& allocator) noexcept : name(allocator) {
        }

        TypeId owner{};
        Guid id{};
        String name;
        void* context = nullptr;
        ScriptLanguageBind bind = nullptr;
        ScriptLanguageCall call = nullptr;
        ScriptAccess access = ScriptAccess::Unspecified;
    };
    Array<HostFunction> hostFunctions_;
    // 엔진 함수 참조를 host 정의 함수 function(hostFunctions_ 번호)으로 묶는다.
    Result<sparks::VmHostBinding> BindHostFunction(const sparks::VmBindRequest& request,
                                                   usize function,
                                                   StringBuilderBase& reason) noexcept;
    EventLinkSink eventSink_{};
    EventEmitSink emitSink_ = nullptr;
    void* emitContext_ = nullptr;
    FragmentEndSink fragmentSink_ = nullptr;
    void* fragmentContext_ = nullptr;
    // 엔진 함수 호출 안에서 거부된 요청을 VM 무시 기록으로 넘긴다(ls3-D3 — 모르는 code는 Error).
    void NoteRefused(sparks::VmHostCall& call, StringView function, ObjectHandle target,
                     StringView code) noexcept;
    // 마지막으로 거부된 엔진 요청의 대상과 그 요청을 낸 엔진 함수 이름(모듈 문자열 — 모듈은
    // runtime보다 오래 산다)이다. CallNative가 적고, VM은 같은 host 호출이 성공으로 돌아온 직후
    // 같은 스레드에서 OnIgnored를 부르므로(VmHostCall::Ignore 계약) 그 사이 다른 호출이 덮지
    // 않는다. OnIgnored가 읽고 비운다(위치가 이미 있어 알리지 않으면 다음 NoteRefused가 덮는다 —
    // ls3-D3).
    ObjectHandle ignoredTarget_{};
    StringView ignoredFunction_;
    VirtualSink virtualSink_ = nullptr;
    void* virtualContext_ = nullptr;
    // VM struct 값 쓰기의 중첩 수다(자기 참조 struct — 상자 원소마다 새 쓰기 — 의 C 스택 방어,
    // XF-D31: 엔진 값의 깊이는 Core 붙이기가 정확히 막는다).
    usize writeNesting_ = 0;
    // 마지막 Fault의 원인 오류다(ReplayFieldWrite가 fault를 오류로 돌려준다).
    ErrorCode lastFault_ = ErrorCode::None;
    // 등록한 리터럴 공급자·host 언어 함수(22절 a-D4 — 내장 Tag는 테이블 밖)와 태그 사전이다.
    struct LiteralProviderEntry {
        explicit LiteralProviderEntry(Allocator& allocator) noexcept : kind(allocator) {
        }

        String kind;
        void* context = nullptr;
        ScriptLiteralBind bind = nullptr;
        ScriptLiteralMake make = nullptr;
    };
    struct LanguageFunctionEntry {
        explicit LanguageFunctionEntry(Allocator& allocator) noexcept : name(allocator) {
        }

        String name;
        void* context = nullptr;
        ScriptLanguageBind bind = nullptr;
        ScriptLanguageCall call = nullptr;
        ScriptAccess access = ScriptAccess::Unspecified;
    };
    struct LanguageEventEntry {
        explicit LanguageEventEntry(Allocator& allocator) noexcept : name(allocator) {
        }

        String name;
        void* context = nullptr;
        ScriptLanguageEventBind bind = nullptr;
        ScriptLanguageEventConnect connect = nullptr;
        ScriptLanguageEventDisconnect disconnect = nullptr;
        ScriptAccess access = ScriptAccess::Unspecified;
    };
    // CheckModuleAccess의 분류 조회다: host 언어 함수(내장 함수는 World, 없는 이름은
    // Unspecified), 엔진 함수 참조(host 정의 함수 먼저), 언어 이벤트(없는 이름이면 거짓).
    ScriptAccess LanguageFunctionAccess(StringView name) const noexcept;
    Result<ScriptAccess> EngineFunctionAccess(const sparks::BytecodeRef& ref) noexcept;
    bool LanguageEventAccess(StringView name, ScriptAccess& out) const noexcept;
    Array<LiteralProviderEntry> literalProviders_;
    Array<LanguageFunctionEntry> languageFunctions_;
    Array<LanguageEventEntry> languageEvents_;
    // host 값 종류마다의 생존 질의다(c2-D2 — 종류 번호가 색인, None 칸은 비어 있다).
    struct HostValueKindEntry {
        ScriptHostValueQuery query = nullptr;
        void* context = nullptr;
        ScriptHostValueOps ops;
    };
    HostValueKindEntry hostValueKinds_[static_cast<usize>(ScriptHostValueKind::Count)] = {};
    // host 값이 살아 있는지다(종류 질의가 없으면 거짓).
    bool IsHostValueAlive(uint64 value) const noexcept;
    const tags::TagDictionary* tags_ = nullptr;
    // 태그 저장 struct의 멤버 FieldId다(PrepareTagValues가 처음 채운다 — 22.5절 a2-D2).
    Guid tagIdField_{};
    Guid tagSetTagsField_{};
    // 스크립트 `Loc` 테이블(23.2절 b-D7·b-D8): 패턴(키·원문·host allocator의 패턴 Text — 이 host가
    // 소멸할 때 놓는다, 추가만 한다), 키 → 최신 패턴 색인, 묶은 리터럴마다 패턴과 인자 배치(창의
    // 순서)다.
    enum class LocArgumentKind : uint8 {
        Signed,
        Unsigned,
        Real,
        String,
        Text
    };
    struct LocPattern {
        explicit LocPattern(Allocator& allocator) noexcept : key(allocator), source(allocator) {
        }

        String key;
        String source;
        Text* text = nullptr;
    };
    struct LocArgument {
        explicit LocArgument(Allocator& allocator) noexcept : name(allocator) {
        }

        String name;
        LocArgumentKind kind = LocArgumentKind::Signed;
    };
    struct LocLiteral {
        explicit LocLiteral(Allocator& allocator) noexcept : arguments(allocator) {
        }

        uint32 pattern = 0;
        Array<LocArgument> arguments;
    };
    Array<LocPattern> locPatterns_;
    HashMap<String, uint32> locKeys_;
    Array<LocLiteral> locLiterals_;
    // 클래스 이름 테이블(23장 27.7절 g4a-D1): 번호 - 1 → TypeId, TypeId → 번호 - 1이다.
    Array<TypeId> classNames_;
    HashMap<TypeId, uint32> classNumbers_;
    // 클래스 이름 번호의 도구 이름을 붙인다(AppendName — 테이블 밖이면 거짓).
    bool AppendClassName(uint64 value, StringBuilderBase& out) noexcept;
    // struct 멤버 slot들의 엔진 값이다(ClassRef는 멤버 slot 수로, Name은 39절, 그 밖은 FromScalars
    // — VM이 만들 수 없는 값이면 거짓).
    bool MemberFromScalars(const StructMember& member, const uint64* slots,
                           FieldValue& out) noexcept;
};

} // namespace rocks
