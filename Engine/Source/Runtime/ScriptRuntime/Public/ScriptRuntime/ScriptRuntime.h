#pragma once

#include <Base/Compiler.h>
#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Memory/UniquePtr.h>
#include <Meta/FieldNetMeta.h>
#include <ScriptRuntime/ScriptHost.h>
#include <ScriptRuntime/ScriptModuleStanding.h>
#include <ScriptRuntime/ScriptRegeneration.h>
#include <ScriptRuntime/ScriptTypeShare.h>
#include <SparksVm/VmSession.h>

namespace rocks {

namespace detail {
struct ScriptClassRecord;
struct ScriptEnumRecord;
struct ScriptStructRecord;
struct ScriptClassOps;
struct ScriptEventOps;
struct ScriptVirtualOps;
struct ScriptEventBlock;
class ScriptEventLinks;
struct ScriptSharedModule;
struct ScriptValueRevision;
struct ScriptReloadStep;
struct ScriptRegeneration;
struct ScriptRegenerationItem;
struct ScriptRegistrationHolder;
enum class ScriptHolderKind : uint8;
class ScriptTraceRecorder;
} // namespace detail

struct ScriptLifecycleEntry;

// 등록한 WorldService 클래스 하나다(Docs/Design/ScriptRuntime/15-EI3f.ko.md 19.5절 f2b-D1 —
// ScriptRuntime::ServiceClasses가 채운다). name은 모듈 문자열이라 runtime이 그 모듈을 쥔 동안
// 유효하다.
// Spawn 상한이다(SL 8.4절 — Docs/Design/ScriptRuntime/25-EI4-Plan.ko.md 29.18절 b-D6): 한 실행
// 조각(중첩 진입 포함)과 한 스크립트 단계의 생성 수다. 넘는 생성은 부른 조각의 BudgetExceeded다.
inline constexpr uint32 ScriptMaxSpawnsPerFragment = 1024;
inline constexpr uint32 ScriptMaxSpawnsPerStage = 8192;

// runtime이 게임을 돌리지 않는 자리에 묶였는지다(ScriptRuntime::SetEditMode).
enum class ScriptEditMode : uint8 {
    None,    // 게임·Tryout World — 스크립트가 돈다
    World,   // 레벨 편집 World — EditorScriptScope 안의 재정의 호출만 돈다
    Detached // 쿠킹·복제·prefab 펼치기의 임시 Registry — 등록과 생성 초기화만 한다
};

// 한 스레드의 동기 스크립트 진입(C++ 가상 함수의 Sparks 재정의 호출) 깊이 상한이다(Docs/Design/
// ScriptRuntime/44-EI10d.ko.md 33.10절 d-D9 — VM의 VmMaxNestedEntries와 같은 값, 다른 session으로
// 가는 진입도 센다). 넘는 호출은 C++ 구현으로 간다(CapacityExceeded — Error 로그 한 번).
inline constexpr uint32 ScriptMaxSyncNesting = 32;

// ScriptRuntime::RunSnippet으로 돌린 코드의 끝이다.
struct ScriptSnippetOutcome {
    explicit ScriptSnippetOutcome(Allocator& allocator) noexcept
        : value(allocator), faultModule(allocator) {
    }

    // Returned, Ended(실패한 `try`)나 Faulted다.
    sparks::VmOutcome outcome = sparks::VmOutcome::Returned;
    // Returned면 결과의 표기(값이 없으면 비었다), Ended면 실패의 `Error` 이름이다.
    String value;
    sparks::VmFaultKind fault = sparks::VmFaultKind::None;
    // fault가 난 게임 모듈의 경로다. 비면 돌린 코드 자신이다.
    String faultModule;
    // fault가 난 줄이다(1부터, 모르면 0).
    uint32 faultLine = 0;
    // 실행한 명령 수다.
    uint64 steps = 0;
};

struct ScriptServiceClass {
    TypeId type{};
    StringView name;
    // 기반 사슬을 모은 수명 hook 비트(ExternalLifecycleHookBit)다.
    uint32 lifecycleHooks = 0;
    // 클래스에 `@tick` 인자가 있는지다(service는 아직 받지 않는다 — f2b-D2).
    bool tickDefaults = false;
};

class ScriptRuntime;

// ScriptRuntime::ReloadModules의 결과다(Docs/Design/ScriptRuntime/28-EI6-Plan.ko.md 32.4절 a-D8).
struct ScriptReloadReport {
    // 새 revision으로 바꾼 모듈 수(묶음 — 바뀐 bytecode와 그것을 import하는 모듈)다. 0이면 할 일이
    // 없었다(vm은 비었다).
    uint32 modules = 0;
    // 참조가 없어 놓은 옛 revision 수다.
    uint32 released = 0;
    // R2(32.7절 b-D7): 새 TypeSchema revision을 등록한 클래스 수, 더한·지운 클래스 수, revision을
    // 바꾼 객체 수와 교체를 기다리는 객체 수(Borrow 등으로 Busy — 프레임 끝마다 다시 한다).
    uint32 typeRevisions = 0;
    uint32 addedClasses = 0;
    uint32 removedClasses = 0;
    uint32 replacedObjects = 0;
    uint32 pendingReplacements = 0;
    // 모듈 목록 변경(32.26절 EI6b6): 더한 모듈 수와 뺀 모듈 수다.
    uint32 addedModules = 0;
    uint32 removedModules = 0;
    // R3 재생성(30장 32.42절 c4b-D8): 새로 만들어 생성을 끝낸 객체 수, 잃은 객체 수(만들기·값·
    // 되쓰기·끝내기 실패 — 원인은 Error 로그), 새 객체에 되쓴 VM 필드 값 보고의 합이다.
    uint32 regenerated = 0;
    uint32 regenerationLost = 0;
    sparks::VmRestoreReport regenerationValues{};
    // 재생성 객체의 선언 subobject(32.47절 c5-D6): 새 객체의 같은 SubobjectGuid·타입 subobject와
    // 짝 지은 수, 짝이 없어 버린 옛 subobject 수(클래스가 지웠거나 타입을 바꿨다), 새 부분을 만들지
    // 못해 잃은 수(실행 중 부분 다시 만들기 실패·부모 부분을 잃음 — 32.75절 c6a-D6, 원인은 로그).
    uint32 regeneratedParts = 0;
    uint32 regenerationDroppedParts = 0;
    uint32 regenerationLostParts = 0;
    // 재생성 객체와 짝 지은 부분의 엔진 필드(32.52절 c5b-D6·32.56절 c5b2-D3): 생성을 끝낸 새 객체에
    // 옮긴 수, 버린 수, 잃은 수(쓰기 실패와 되쓰기·생성 끝 실패로 잃은 새 객체에 썼던 필드).
    uint32 regenerationFields = 0;
    uint32 regenerationFieldsDropped = 0;
    uint32 regenerationFieldsLost = 0;
    sparks::VmReloadReport vm{};
};

// runtime 수명의 통지를 받는 시스템 bridge다(Docs/Design/ScriptRuntime/25-EI4-Plan.ko.md 29.5절
// a1-D6 — 에셋 bridge의 표시 회수 등). frameEnd는 World 프레임 끝 단계(스크립트 단계 밖 —
// ScriptRuntime::NotifyFrameEnd)에서, resuming은 World 프레임마다 물리 이벤트를 전달하고 기다리는
// 실행을 재개하기 바로 앞에서(ScriptRuntime::NotifyResuming — 여기서 끝낸 요청은 같은 프레임에
// 재개되고, World의 객체를 옮겨도 된다), closed는 CloseSession이 VM session을 닫은 뒤(또는 닫지
// 않고 runtime이 소멸할 때) 한 번 불린다. worldEnding은 묶인 World가 끝날 때 불린다: 게임 진행과
// 정리 hook이 끝났고 Registry는 아직 열려 있다. bridge가 쥔 엔진 객체의 루트를 여기서 놓는다(남으면
// Registry를 닫을 수 없다). 함수는 null일 수 있다(모두 null은 안 된다). VM 실행을 열지 않아야
// 한다. context는 runtime보다 오래 살거나 먼저 RemoveListener로 뺀다.
//
// 사용 예:
//   const ScriptRuntimeListener listener{&bridge, &OnFrameEnd, &OnClosed};
//   (void)runtime.AddListener(listener);   // 모듈을 더하기 전에
struct ScriptRuntimeListener {
    void* context = nullptr;
    void (*frameEnd)(void* context, ScriptRuntime& runtime) noexcept = nullptr;
    void (*closed)(void* context, ScriptRuntime& runtime) noexcept = nullptr;
    void (*worldEnding)(void* context, ScriptRuntime& runtime) noexcept = nullptr;
    void (*resuming)(void* context, ScriptRuntime& runtime) noexcept = nullptr;
};

// Sparks 실행의 한 묶음이다(Docs/Design/ScriptRuntime/README.ko.md SR-D2·4절 EI2b·10절 EI2d2): host
// (ScriptHost), 링크한 모듈들, VM session, 등록한 Sparks 클래스 타입을 가진다. ObjectRegistry
// 하나에 묶이고 Registry 소유 스레드에서만 쓴다. 편집기 World와 Tryout World는 이 묶음을 공유하지
// 않는다.
//
// 종료 순서(SR-D2 — 계약): (1) 스크립트 클래스 객체를 모두 파괴·회수한다(`registry.Shutdown` 포함 —
// release hook이 session Detach를 부른다), (2) 이 묶음이 등록한 스크립트 타입을 해제한다
// (UnregisterClasses — 함수표 context가 이 묶음을 가리킨다), (3) 이 묶음을 소멸한다, (4) Registry를
// 소멸한다. 소멸할 때 붙은 instance나 등록이 남아 있으면 계약 위반이라 Fatal이다(엔진 객체의 attach
// 표지·타입 함수표가 해제된 문맥을 가리킨다). 새 Registry가 같은 slot·generation을 다시 쓰므로, 옛
// Registry의 Ref가 session에 남은 채 다른 Registry에 쓰지 않는다.
//
// 사용 예:
//   ScriptRuntime runtime(allocator, registry, registry.OwnerAccess());
//   StringBuilder<256> reason(allocator);
//   auto linked = runtime.AddModule(bytecode, reason);   // bytecode는 runtime보다 오래 산다
//   auto registered = runtime.RegisterClasses(*linked.Value(), reason);
//   auto object = registry.NewObject<Object>(access, classTypeId);   // attach가 instance를 붙인다
//   ...
//   runtime.FlushFieldWrites();                          // VM 진입이 끝난 뒤(VM 실행 밖)
//   (void)registry.Shutdown(access);
//   (void)runtime.UnregisterClasses();

// Sparks 클래스가 선언한 `@net` 필드 하나다(ScriptRuntime::NetFields).
struct ScriptNetField {
    Guid field{};
    // 표준 복제 컨테이너(`NetArray<T>`…)면 그 종류다. 값 형식만으로는 보통 배열과 가릴 수 없다.
    // net.maxCount가 0이면 1,024개까지다.
    sparks::BytecodeNetContainer container = sparks::BytecodeNetContainer::None;
    // 엔진 복제 필드와 같은 지정자다. order는 이 클래스의 `@net` 필드 가운데 선언 순서(0부터)다.
    FieldNetMeta net{};
};

// reload가 next를 now의 새 revision으로 보는지다(28장 32.4절 a-D1 — 원문 content hash, interface
// hash, 함수 수, 함수 이름·본문 hash, hook의 `@tick` 값 중 하나라도 다르다. 같은 객체는 바뀌지
// 않았다). 다른 모듈의 상수를 쓴 attribute 인자는 원문이 같아도 값이 바뀔 수 있다(56장 7b-D9).
// ReloadModules는 바뀌지 않은 모듈의 지금 revision(now 객체)을 계속 쓴다. 그래서 프로그램을 세대로
// 쥐는 쪽은 바뀌지 않은 모듈을 새 세대에서도 now 객체로 넘기고 살려 둔다(ScriptGameSubsystem —
// 34장 32.92절 EI6e3b 리뷰 M1).
//
// 사용 예:
//   if (!ScriptModuleRevisionChanged(current, loaded)) { /* current를 새 세대에 넣는다 */ }
ROCKS_SCRIPTRUNTIME_API bool
ScriptModuleRevisionChanged(const sparks::BytecodeModule& now,
                            const sparks::BytecodeModule& next) noexcept;

// 물리 hook 종류다(SL 5.1절 — 15장 19.9절 f3-D5).
enum class ScriptPhysicsHook : uint8 {
    TriggerEnter,
    TriggerExit,
    CollisionEnter,
    CollisionExit
};

class ROCKS_SCRIPTRUNTIME_API ScriptRuntime final {
public:
    // share는 등록을 함께 쓰는 공유 객체다(16장 20.3절 g2-D1 — runtime보다 오래 살아야 한다).
    // null이면 runtime이 자기 전용 공유 객체를 쥔다(공유하지 않는다). 공유 객체의 TypeRegistry가
    // registry의 것과 다르거나 registry에 이미 다른 runtime이 묶였거나 자리가 없으면 Fatal이다(계약
    // 위반 — ScriptSession이 앞에서 거른다).
    ScriptRuntime(Allocator& allocator, ObjectRegistry& registry, const ObjectAccessContext& access,
                  ScriptTypeShare* share = nullptr) noexcept;
    // 붙은 instance나 등록한 클래스가 남아 있으면 Fatal(종료 순서 위반)이고, 아니면 session을 닫고
    // 모듈을 놓는다.
    ~ScriptRuntime() noexcept;

    ScriptRuntime(const ScriptRuntime&) = delete;
    ScriptRuntime& operator=(const ScriptRuntime&) = delete;

    ScriptHost& Host() noexcept {
        return host_;
    }

    sparks::VmSession& Session() noexcept {
        return session_;
    }

    // 자기 클래스 기록의 캡처한 초기값이 쥔 Ref 값을 방문한다(25장 29.32절 c4-D6 — 캡처는 session
    // 밖이라 Session().VisitRefValues가 보지 않는다). 에셋 bridge의 표시 회수가 캡처만 가리키는
    // 칸을 가른다.
    //   (void)runtime.VisitCapturedRefValues(&PinAsset, &assets);
    // 실패: visit이 null이면 InvalidArgument.
    Result<void> VisitCapturedRefValues(sparks::VmSession::RefVisitor visit,
                                        void* context) const noexcept;

    // 등록을 함께 쓰는 공유 객체다(생성 인자 또는 자기 전용 — 16장 20.3절).
    ScriptTypeShare& TypeShare() noexcept {
        return *share_;
    }

    // host 정의 이벤트를 더한다(15장 19.14절 f3e-D1 — ScriptHost::DefineHostEvent). 링크가 정의를
    // 보므로 모듈을 더하기 전에 부른다. 결과는 정의 번호다(EmitHostEvent에 넘긴다). 실패: 모듈을
    // 이미 더했으면 WrongContext(원인 로그), 그 밖은 ScriptHost::DefineHostEvent와 같다.
    Result<uint32> DefineHostEvent(const ScriptHostEventDesc& desc) noexcept;

    // host 정의 엔진 함수를 더한다(25장 29.18절 b-D6 — ScriptHost::DefineHostFunction, 예
    // `World.Spawn`). 링크가 정의를 보므로 모듈을 더하기 전에 부른다. 실패: 모듈을 이미 더했으면
    // WrongContext(원인 로그), 그 밖은 ScriptHost::DefineHostFunction과 같다.
    Result<void> DefineHostFunction(const ScriptHostFunctionDesc& desc) noexcept;

    // spawn 범위를 연다(25장 29.18절 b-D3·b-D6). host 정의 생성 함수가 host 호출 안에서 생성 동안
    // 연다. 범위 안에서는 World 수명 통로(RunLifecycle)의 Awake·Enable이 부른 조각 안에서 중첩으로
    // 돌고(예산·호출 깊이를 나누고 정지하지 않는다, 발행은 부른 조각 뒤에 전달된다), 새 스크립트
    // 객체의 instance 붙이기·`$init`·떼기(생성 실패의 정리)가 된다. 여는 것이 생성 하나를 센다(조각
    // ScriptMaxSpawnsPerFragment·단계 ScriptMaxSpawnsPerStage). 반환은 EndSpawnScope에 넘길 번호다.
    // 사용 예(host 정의 함수 call 안):
    //   auto scope = runtime.BeginSpawnScope();
    //   if (!scope) { return sparks::VmFaultKind::BudgetExceeded; }  // 상한(원인 Error 로그)
    //   auto actor = world.SpawnActor(type);
    //   static_cast<void>(runtime.EndSpawnScope(scope.Value()));
    // 오류: 실행 중이 아니면(host 호출 밖) WrongContext, 편집 모드면 WrongContext(원인 Error 로그 —
    // 레벨 구성은 에디터의 편집 기록을 거친다), 깊이(sparks::VmMaxSpawnNesting)·생성 수
    // 상한을 넘으면 CapacityExceeded(원인 Error 로그).
    Result<uint64> BeginSpawnScope() noexcept;

    // 엔진 코드가 객체를 만드는 동안의 spawn 범위를 연다(25장 29.18절 b-D9). 스크립트가 부른 C++
    // 함수가 Sparks 클래스의 Actor·Component를 만들 때 World의 생성 함수들이 부른다. 스크립트가
    // 돌고 있지 않거나, 생성 host 함수가 연 범위 안이면 열 것이 없어 NoSpawnScope를 돌려준다. 생성
    // 수 상한(ScriptMaxSpawnsPerFragment 등)에는 세지 않는다(그 상한은 스크립트의 생성 함수
    // 몫이다). 번호를 받았으면 EndSpawnScope로 닫는다. 오류: 깊이 상한을 넘으면
    // CapacityExceeded(원인 Error 로그).
    Result<uint64> BeginEngineSpawn() noexcept;

    // 연 범위가 없다는 BeginEngineSpawn의 반환이다.
    static constexpr uint64 NoSpawnScope = 0;

    // scope(BeginSpawnScope·BeginEngineSpawn의 반환)를 닫는다. 가장 안쪽 범위여야 한다(아니면
    // InvalidArgument).
    Result<void> EndSpawnScope(uint64 scope) noexcept;

    // object를 this로 기다리는 Sparks 비동기를 취소한다(46장 33.12절 so-D9 — World
    // CancelPendingScriptCalls, UE AbortLatentActions): 그 instance가 시작했거나 그 instance를
    // this로 쓰는 frame이 있는 정지 실행이다(sparks::VmSession::CancelWaitingCalls). 실행 중에도
    // 부를 수 있고 지금 도는 조각은 취소하지 않는다. 그 객체의 시작 전 떼어 낸 실행 요청(`Launch`
    // — 50장 dl-D3)도 지운다. 결과는 끝난 정지 실행 수와 지운 요청 수의 합이다(붙은 instance가
    // 없으면 0). 오류: handle 변환 실패(다른 Registry·무효 handle)는 그 오류. 사용 예:
    //   auto cancelled = runtime.CancelPendingCalls(node);
    Result<uint32> CancelPendingCalls(ObjectHandle object) noexcept;

    // object의 함수를 더 부르지 않는지다(46장 33.12절 so-D12). 세 번 멈춰 격리됐거나 이 진입이
    // 끝나면 격리한다. 붙은 instance가 없으면 거짓이다.
    bool RefusesCalls(ObjectHandle object) const noexcept;

    // 이 runtime이 reload를 확정한 수다(46장 33.12절 so-D11). 함수 본문만 바뀐 reload는
    // TypeSchema revision을 바꾸지 않으므로, 스크립트를 다시 읽었는지는 이것으로 본다.
    uint32 ReloadCount() const noexcept {
        return reloadCount_;
    }

    // 리터럴 공급자·host 언어 함수를 더한다(18장 22절 a-D4 — 시스템 bridge가 `Loc`·`Action`·
    // `CVar` 등을 잇는다, 내장 Tag는 이미 있다). 링크가 표를 보므로 모듈을 더하기 전에 부른다.
    // 실패: 모듈을 이미 더했으면 WrongContext(원인 로그), 그 밖은 ScriptHost::AddLiteralProvider·
    // AddLanguageFunction과 같다(같은 이름 AlreadyExists 등).
    Result<void> RegisterLiteralProvider(const ScriptLiteralProvider& provider) noexcept;
    Result<void> RegisterLanguageFunction(const ScriptLanguageFunction& function) noexcept;

    // 언어 이벤트 공급자를 더한다(20장 24.8절 c3-D3 — `InputAction.Started` 등 안정 ID 없는 Event
    // 참조). 모듈을 더하기 전에 부른다. 실패: 모듈을 이미 더했으면 WrongContext(원인 로그), 그 밖은
    // ScriptHost::AddLanguageEvent와 같다.
    Result<void> RegisterLanguageEvent(const ScriptLanguageEvent& event) noexcept;

    // host 값 종류(InputAction 등)의 생존 질의와 선택 연산(엔진 id 변환 — 23장 27.13절 g5-D2,
    // 유지 자원 해제·로드 조회·타입 표지 — 25장 29.5절 a1-D4)을 둔다(20장 24.5절 c2-D2 — 그 종류의
    // 리터럴 공급자와 함께 등록한다). 모듈을 더하기 전에 부른다. 실패: 모듈을 이미 더했으면
    // WrongContext(원인 로그), 그 밖은 ScriptHost::AddHostValueKind와 같다.
    //   (void)runtime.RegisterHostValueKind(ScriptHostValueKind::InputAction, &IsKnownAction,
    //   bridge, ops);
    Result<void> RegisterHostValueKind(ScriptHostValueKind kind, ScriptHostValueQuery query,
                                       void* context, ScriptHostValueOps ops = {}) noexcept;

    // 수명 통지 bridge를 더한다(25장 29.5절 a1-D6). 모듈을 더하기 전에 부른다. 실패: 모듈을 이미
    // 더했으면 WrongContext(원인 로그), 함수가 모두 null이면 InvalidArgument, 할당 실패
    // OutOfMemory.
    Result<void> AddListener(const ScriptRuntimeListener& listener) noexcept;

    // context가 같은 bridge를 모두 뺀다. runtime보다 먼저 끝나는 쪽이 부른다. 통지를 받는 도중에는
    // 부르지 않는다. 없으면 아무 일도 하지 않는다.
    //   runtime.RemoveListener(&bridge);   // bridge를 부수기 전에
    void RemoveListener(const void* context) noexcept;

    // 프레임 끝을 알린다(ScriptWorldSubsystem의 프레임 끝 단계가 부른다 — 스크립트 단계 밖). 닫힌
    // runtime이나 수명 진입 안(호출자 버그 — Error 로그)이면 아무것도 하지 않는다.
    void NotifyFrameEnd() noexcept;

    // 기다리는 실행을 곧 재개한다고 알린다(ScriptWorldSubsystem의 재개 단계가 물리 이벤트 전달 앞에
    // 부른다 — VM 실행 밖). 닫힌 runtime이면 아무것도 하지 않는다.
    void NotifyResuming() noexcept;

    // 묶인 World가 끝난다고 알린다(ScriptWorldSubsystem이 World를 놓을 때 부른다 — Actor와
    // service의 정리 hook 뒤, Registry 종료 전). 닫힌 runtime이면 아무것도 하지 않는다.
    void NotifyWorldEnding() noexcept;

    // object의 Sparks 수 필드 중 `@edit(Min, Max)` 밖의 값을 가까운 경계로 고친다(저장을 읽은 뒤 —
    // Docs/Design/SaveGame.ko.md SV-D20). 클래스와 Sparks 기반이 직접 선언한 필드만 본다. 고쳤으면
    // Warning 로그 한 줄을 남긴다. Changed는 내지 않는다. Sparks 객체가 아니면 할 일이 없다. 실패:
    // 이 runtime의 Registry 객체가 아니면 WrongContext.
    Result<void> ClampEditRanges(ObjectHandle object) noexcept;

    // C++이 부른 object의 Sparks 재정의 가운데 끝까지 돌지 못해 C++ 구현이 대신 돈 횟수다. C++
    // 구현이 대신 돌면 안 되는 호출(저장 데이터의 변환 — SaveGame SV-D21)은 앞뒤의 값을 견주어
    // 실패를 안다. Sparks 객체가 아니면 0이다.
    //
    // 사용 예:
    //   const uint32 before = runtime.OverrideFailures(object);
    //   save.OnLoaded(version);
    //   if (runtime.OverrideFailures(object) != before) { ... }
    uint32 OverrideFailures(ObjectHandle object) const noexcept;

    // 모듈 상태를 답하는 쪽을 둔다(기본은 없음 — 모두 Game). ScriptSession이 부른다.
    void SetModuleStandingSource(const ScriptModuleStandingSource& source) noexcept {
        standing_ = source;
    }

    // 경로가 path인 모듈의 상태다.
    ScriptModuleStanding ModuleStanding(StringView path) const noexcept;

    // Sparks 클래스 type을 선언한 모듈의 경로다. 이 runtime에 등록한 Sparks 클래스가 아니면 비었다.
    // 모듈 문자열이라 runtime이 그 모듈을 쥔 동안 유효하다.
    StringView ClassModule(TypeId type) const noexcept;

    // Sparks 클래스 type의 코드를 나타내는 값이다. 클래스를 선언한 모듈과, 그 모듈이 직접 또는
    // 거쳐서 import하는 모듈의 모든 함수 본문이 든다. 위치와 주석은 들지 않는다. 코드가 만든 결과를
    // 저장해 두고 코드가 바뀌면 다시 만드는 쪽이 쓴다. 이 runtime에 등록한 Sparks 클래스가 아니면
    // 0이다. 모듈의 함수를 모두 읽으므로 부르는 쪽이 ReloadCount가 그대로인 동안 기억해 둔다. 오류:
    // 할당 OutOfMemory.
    //
    // 사용 예:
    //   auto code = runtime.ClassCodeHash(type);
    //   if (code && code.Value() != saved.code) { /* 다시 만든다 */ }
    Result<ContentHash> ClassCodeHash(TypeId type) const noexcept;

    // Sparks 클래스 type이 스스로 선언한 `@net` 필드의 복제 지정자를 선언 순서로 준다(56장 7b-D7).
    // 물려받은 필드는 기반 클래스의 TypeId로 다시 부른다. 엔진 FieldSchema::net에는 아직 싣지
    // 않는다(Sparks 필드는 객체 밖에 있고 복제가 그런 필드를 읽는 일은 GameNetworking NW15다). 이
    // runtime에 등록한 Sparks 클래스가 아니거나 `@net` 필드가 없으면 비었다. 다음 reload나 등록
    // 해제까지 유효하다.
    //
    // 사용 예:
    //   for (const ScriptNetField& entry : runtime.NetFields(type)) {
    //       if (entry.net.condition == NetFieldCondition::OwnerOnly) { ... }
    //   }
    Span<const ScriptNetField> NetFields(TypeId type) const noexcept;

    // 경로가 path인 모듈의 클래스로 만든 붙은 instance를 out 끝에 더한다(순서는 정해지지 않는다).
    // 파괴를 요청했지만 아직 정리하지 않은 객체도 든다. 실패: 할당 OutOfMemory(더한 항목은 남는다).
    //
    // 사용 예(모듈을 내리기 전에):
    //   if (auto listed = runtime.ModuleInstances("Rain", left); !listed) { return listed; }
    Result<void> ModuleInstances(StringView path, Array<ObjectHandle>& out) const noexcept;

    // Tag 리터럴·`Tag.Find`·`TagSet.*`의 태그 사전을 둔다(22절 a-D6 — null이면 없음, 사전은 이
    // runtime보다 오래 산다). 모듈을 더하기 전에는 바꿀 수 있고, 뒤에는 같은 사전만 받는다(링크된
    // 리터럴 번호가 그 사전의 것이다 — 다르면 WrongContext, 원인 로그). ScriptSession이 World의
    // 사전으로 부른다(BindWorld·travel).
    //   runtime.SetTagDictionary(world.Tags());
    Result<void> SetTagDictionary(const tags::TagDictionary* dictionary) noexcept;

    // module(이 runtime보다 오래 산다)을 이 host로 링크하고, 그 모듈의 다른 모듈 참조를 그 모듈과
    // 지금까지 더한 모듈 안에서 풀고(앞선 모듈의 import는 바꾸지 않는다 — 나중 모듈을 import하는
    // 앞선 모듈은 지원하지 않는다), session 모듈 목록에 더한다. 결과는 링크한 모듈이다(runtime 수명
    // 동안 유효). 실패: 링크·풀기 거부는 그 오류와 reason(영어 한 줄), 같은 경로의 모듈
    // InvalidArgument, 할당 실패 OutOfMemory — 실패하면 아무것도 더하지 않는다.
    Result<const sparks::VmLinkedModule*> AddModule(const sparks::BytecodeModule& module,
                                                    StringBuilderBase& reason) noexcept;

    // 서로 import하는 모듈 묶음(순환 묶음 — 각 모듈은 이 runtime보다 오래 산다)을 한꺼번에 더한다
    // (Docs/Design/ScriptRuntime/34-EI6e.ko.md 32.92절 e-D8). 묶음 모듈을 모두 링크한 뒤 그 다른
    // 모듈 참조를 묶음과 지금까지 더한 모듈 안에서 푼다. VM과 모듈 표에는 모듈 단위 타입 의존
    // 순(타입이 필요한 모듈이 먼저, 의존이 허락하는 한 목록 순 — RegisterClasses(span)가 같은
    // 순서로 등록한다) 으로 넣고, linked가 그 순서의 링크 모듈이다(runtime 수명 동안 유효).
    // 하나짜리는 AddModule과 같다.
    //   Array<const sparks::VmLinkedModule*> linked(allocator);
    //   if (runtime.AddModules(group, linked, reason)) {
    //       (void)runtime.RegisterClasses(linked.View(), reason);
    //   }
    // 실패(reason에 영어 한 줄 — 실패하면 아무것도 더하지 않는다): 빈 묶음·null 모듈
    // InvalidArgument, 모듈 단위 타입 의존 순환 Unsupported(순환의 모듈마다 증거), 링크·풀기
    // 거부는 그 오류, 같은 경로의 모듈 InvalidArgument, 할당 실패 OutOfMemory.
    Result<void> AddModules(Span<const sparks::BytecodeModule* const> modules,
                            Array<const sparks::VmLinkedModule*>& linked,
                            StringBuilderBase& reason) noexcept;

    // 마지막 AddModule·AddModules가 더한 묶음(linked — 그 호출이 준 순서)을 runtime에서 뺀다: VM
    // session에서 빼고 그 호출이 더한 host 묶음·클래스 ID를 자른다(34장 32.92절 e-D8 — 등록에
    // 실패한 묶음을 고쳐 같은 runtime에 다시 더할 수 있게). 등록하지 않았거나 RegisterClasses가
    // 되돌린 묶음에만 쓴다.
    //   if (!runtime.RegisterClasses(linked.View(), reason)) {
    //       runtime.RemoveAddedModules(linked.View());
    //   }
    // linked가 마지막으로 더한 묶음이 아니거나, 그 뒤 다른 모듈·host 묶음·클래스 ID가 더해졌거나,
    // 그 모듈이 등록되어 있으면 계약 위반이다(Fatal — 자르기가 남의 것까지 자른다).
    void RemoveAddedModules(Span<const sparks::VmLinkedModule* const> linked) noexcept;

    // 새 프로그램 modules(모듈 전체 — 경로 집합이 지금 모듈과 같다, 이 runtime보다 오래 산다)로
    // reload를 한다(Docs/Design/ScriptRuntime/28-EI6-Plan.ko.md 32.4절 a-D1–a-D5·32.7절).
    // 바뀌지 않은 모듈(ScriptModuleRevisionChanged가 거짓)은 지금 revision 객체를 계속 쓰므로 그
    // 객체도 runtime보다 오래 살아야 한다(modules의 같은 경로 객체는 쓰지 않는다).
    // bytecode가 바뀐 모듈(원문 hash 또는 함수 본문 hash가 다르다)과 그 함수·Sparks 클래스 필드를
    // (전이적으로) import하는 모듈이 묶음이고, 묶음 모듈마다 새 revision을 링크해 VM에 한 번에
    // 적용한다(all-or-nothing — 실패하면 이전 revision 그대로). 등록 서명이 바뀐 모듈은 R2다(EI6b1
    // — 바뀐 클래스는 TypeSchema revision을 등록하고 붙은 객체의 revision을 바꾼다, 더한 클래스는
    // 등록하고 instance 없는 지운 클래스는 해제한다). 수명 hook·`@tick` 변경도 R2다(EI6b2 — 바뀐
    // 객체마다 revision 관찰자가 불린다). 끝에 Tick 중지가 풀린 객체를 알리고, Start가 없어져
    // 실행이 취소된 객체의 Start를 끝낸다(SettleStarts). 노출 이벤트 변경도 R2다(EI6b3 — instance의
    // 엔진 구독·바인딩은 같은 FieldId·같은 배치의 이벤트로 옮기고, 매개변수가 바뀌거나 지운
    // 이벤트의 바인딩은 Warning 뒤 버린다). executions는 정지 실행 처리다(Tryout 기본 Cancel —
    // SL 12.4절).
    //
    // 사용 예(reload 경계 — VM 실행 밖):
    //   StringBuilder<256> reason(allocator);
    //   auto report = runtime.ReloadModules(next, sparks::VmReloadExecutions::Cancel, reason);
    //   if (!report) { /* reason: 원인, 이전 revision 유지 */ }
    //
    // 실패(reason에 영어 한 줄): VM 실행 중·수명 진입 안 WrongContext, 경로 없는 모듈·모듈 목록
    // 변경(추가·삭제 — EI6b6) InvalidArgument, 바뀐 클래스의 이벤트 발행 중 WrongContext, 아직 받지
    // 않는 R2(Sparks enum·struct 선언 EI6b4, 다른 runtime과 함께 쓰는 모듈 EI6b5, 기반·소유
    // component·엔진 배치 변경 EI6c — reason이 단계를 말한다) Unsupported, 링크·import 풀기·VM 계획
    // 거부·TypeRegistry 거부는 그 오류, 할당 실패 OutOfMemory.
    Result<ScriptReloadReport> ReloadModules(Span<const sparks::BytecodeModule* const> modules,
                                             sparks::VmReloadExecutions executions,
                                             StringBuilderBase& reason) noexcept;

    // reload가 바꾼 뒤 아직 쥔 옛 revision 수다(정지 실행·초기값 캡처가 참조한다 — 참조가 끝나면
    // 프레임 끝에 놓는다, 32.4절 a-D5).
    usize RetiredModules() const noexcept {
        return retired_.Size();
    }

    // R2 reload가 바꾸거나 지운 뒤 아직 쥔 옛 클래스 기록 수다(그 TypeSchema revision이
    // TypeRegistry에 남아 있는 동안 — 옛 revision 함수표의 context다, 32.7절 b-D6).
    usize RetiredClassRecords() const noexcept {
        return retiredClasses_.Size();
    }

    // R2 reload가 바꾸거나 지운 뒤 아직 쥔 옛 Sparks enum·struct 기록 수다(그 revision이
    // TypeRegistry에 남아 있는 동안, 32.15절 b4b-D5).
    usize RetiredValueRecords() const noexcept {
        return retiredValues_.Size();
    }

    // revision 교체를 기다리는 객체 수다(32.7절 b-D5 — 프레임 끝마다 다시 한다).
    usize PendingReplacements() const noexcept {
        return pendingReplacements_.Size();
    }

    // reload 사이에 남은 재생성 표지 수다(32장 32.74절 c5e6-D1): R3 재생성 집합 표지가 선
    // instance와 캡처·초안 대조가 미뤄진 클래스 기록. reload가 끝나면(성공·거부·할당 실패 모두)
    // 0이어야 한다 — 남으면 다음 reload가 그 instance를 재생성 중으로 보거나 선언 component 기본값
    // 요청을 Busy로 돌려준다.
    usize RegenerationMarkers() const noexcept;

    // 이 runtime의 마지막 R3 재생성 묶음 결과다(32장 32.80절 c6c-D1). 성공한 reload와 종료 뒤
    // 거부(옛 revision으로 다시 만든 객체 — 새 handle이다) 모두 채운다. 이 runtime에 닿는
    // reload(단독·공유)가 처음에 비우므로 재생성이 없던 reload 뒤에는 비었다. span은 다음 reload·
    // ReleaseWorld·runtime 소멸까지 유효하고, handle은 그때 묶인 Registry의 것이다.
    //   const ScriptRegenerationOutcome outcome = runtime.LastRegeneration();
    //   for (const ScriptRegenerationPair& pair : outcome.pairs) { /* pair.old → pair.fresh */ }
    ScriptRegenerationOutcome LastRegeneration() const noexcept {
        return ScriptRegenerationOutcome{regenerationPairs_.View(), regenerationEnded_.View(),
                                         regenerationIncomplete_};
    }

    // 이 runtime의 마지막 reload가 새 TypeSchema revision을 등록한 Sparks 클래스의 TypeId다
    // (Docs/Design/ScriptRuntime/35-EI6f.ko.md 32.102절 f3-D6 — R2 제자리 교체와 R3 재생성 모두,
    // 등록 순서). 편집기가 Inspector·거래 기록의 옛 revision 값을 다시 붙이는 데 쓴다. 이
    // runtime에 닿는 reload(단독·공유)가 처음에 비우고 확정 때 채우므로 거부된 reload 뒤에는
    // 비었다. span은 다음 reload·runtime 소멸까지 유효하다.
    Span<const TypeId> LastRevisedTypes() const noexcept {
        return revisedTypes_.View();
    }

    // NotifyFrameEnd의 교체 대기 재시도(R2)가 TypeSchema revision을 바꾼 객체의 Sparks 클래스다
    // (Docs/Design/ScriptRuntime/36-EI6f4.ko.md 32.113절 rm-D2 — 중복 없이 바꾼 순서). reload 확정
    // 뒤 프레임 끝에 바뀐 객체의 거래 기록도 새 revision에 다시 묶도록 ScriptSession::
    // DrainEditChanges가 가져가며 비운다(ClearRetriedTypes). reload는 비우지 않는다(클래스마다
    // 하나라 drain하지 않는 Tryout·Game에서도 쌓이지 않는다). span은 다음 재시도·Clear까지
    // 유효하다.
    Span<const TypeId> RetriedTypes() const noexcept {
        return retriedTypes_.View();
    }

    // 재시도 클래스를 모으다 할당이 실패했는지다(Error 로그 — 받는 쪽은 빠진 것이 있다고 본다).
    bool RetriedTypesIncomplete() const noexcept {
        return retriedTypesIncomplete_;
    }

    // 재시도 클래스 목록과 실패 표시를 비운다(DrainEditChanges가 가져간 뒤).
    void ClearRetriedTypes() noexcept {
        retriedTypes_.Clear();
        retriedTypesIncomplete_ = false;
    }

    // linked(AddModule 결과)가 선언한 Sparks enum(12절 EI2f8e2)·struct(EI2f8e3d — 멤버 의존 순,
    // 기본 이미지는 기본값 함수를 VM으로 불러 만든다)를 먼저, 그 뒤 클래스를 기반 먼저 런타임
    // 타입으로 등록한다(10절 — TypeSchema·함수표 합성, 스크립트 필드는 객체 밖 필드, 초기값 캡처,
    // 끝에 탐침 객체로 레코드 대조 — SR-D13). 다른 모듈 Sparks 기반·struct·enum은 이 runtime이 먼저
    // 등록했어야 한다. 발급 대기이거나 아직 엔진 대응이 없는 멤버를 담은 struct는 건너뛴다(그것을
    // 쓰는 필드가 그 사유로 거부된다 — VM 안에서만 쓰는 struct는 막지 않는다). 모두 성공하거나 이
    // 호출이 등록한 것을 되돌린다. VM 실행 중(host 콜백 안)이나 호출자가 실행 문맥의 반환 값을 쥔
    // 동안 부르지 않는다(기본값 함수 호출이 공유 실행 문맥을 쓴다 — 재진입은 InvalidArgument).
    // 실패(reason에 타입과 사유): TypeId·기반 TypeId 발급 대기 InvalidArgument, 기반·객체 필드
    // 대상이 없음·미등록 Sparks enum·struct NotFound(건너뛴 struct는 그 사유와 오류), 기반이
    // 클래스가 아님 TypeMismatch, 지원하지 않는 필드 형식·component 생성 필드·C++ 추상 기반
    // Unsupported(EI2f), struct 멤버 타입 표기 없음·값 순환·기본값 함수 없음·실행 실패
    // InvalidArgument, struct TYPE 배치와 멤버 형식 불일치·기본값 모양 불일치 TypeMismatch(멤버
    // 이름 사유), 등록 거부는 그 오류(AlreadyExists 등), 레코드 대조 불일치 InvalidArgument(필드
    // 원인 로그), 할당 실패 OutOfMemory.
    Result<void> RegisterClasses(const sparks::VmLinkedModule& linked,
                                 StringBuilderBase& reason) noexcept;

    // AddModules가 준 묶음(그 순서)의 타입을 모듈마다 위 함수로 등록하고, 모두 등록한 뒤 기본값
    // 대조(탐침)를 한다(앞 모듈 클래스의 기본값이 뒤 모듈 클래스 객체를 만들 수 있다 — 32.92절
    // e-D8). 하나라도 실패하면 이 호출이 등록한 모듈을 모두 역순으로 되돌린다(등록 기록·공유 모듈
    // 항목 포함). 하나짜리는 위 함수와 같다. 실패: 빈 묶음 InvalidArgument, 그 밖은 위 함수의 오류.
    Result<void> RegisterClasses(Span<const sparks::VmLinkedModule* const> group,
                                 StringBuilderBase& reason) noexcept;

    // 등록한 클래스를 파생 먼저 해제하고 캡처를 놓은 뒤, Sparks struct·enum을 그 순서로 등록 역순
    // 해제한다(종료 순서 (2)). 객체가 남은 타입·다른 쪽이 lease·의존으로 쥔 struct·enum은
    // TypeRegistry가 Busy를 돌려주고 그것과 아직 남은 것을 그대로 둔다(원인 로그 — 쥔 쪽을 푼 뒤
    // 다시 부르면 이어서 해제한다).
    Result<void> UnregisterClasses() noexcept;

    // 더한 모듈 수와 index번(더한 순 — 묶음은 타입 의존 순, 34장 32.92절 e-D8) 모듈의 bytecode다
    // (시험·진단). index는 ModuleCount() 미만이어야 한다.
    usize ModuleCount() const noexcept {
        return modules_.Size();
    }

    const sparks::BytecodeModule& ModuleAt(usize index) const noexcept {
        return modules_[index]->Module();
    }

    // ---- 기본값 탐침 주입(시험 전용 — 34장 32.92절 e-D8 리뷰 S3) ----

    // 탐침 주입 종류다. Fail은 탐침 대조가 어긋난 것으로 보고(InvalidArgument), Hold는 탐침 객체를
    // 회수하지 못한 것으로 둔다(파괴만 요청하고 수집하지 않는다 — 수집 실패와 같은 상태).
    enum class ProbeInjection : uint8 {
        None,
        Fail,
        Hold
    };

    // 이 호출 뒤 nth번째로 대조하는 탐침(1부터)에 kind를 주입한다. 0이면 주입하지 않는다.
    void InjectProbe(uint32 nth, ProbeInjection kind) noexcept {
        probeInjectAt_ = nth;
        probeInjection_ = kind;
        probeCount_ = 0;
    }

    // 마지막 InjectProbe 뒤 대조한 탐침 수다(건너뛴 대조는 세지 않는다).
    uint32 InjectedProbeCount() const noexcept {
        return probeCount_;
    }

    // 등록한 클래스 수다.
    usize ClassCount() const noexcept {
        return classes_.Size();
    }

    // 붙은 Sparks instance 수다(Docs/Design/ScriptRuntime/38-EI6f3b.ko.md 32.128절 b-D8 — 만들기의
    // attach가 더하고 끝내기·Detach가 뺀다). 편집기가 session을 다시 세워도 되는지(0) 보고 진단에
    // 쓴다.
    usize AttachedInstanceCount() const noexcept {
        return instances_.Count();
    }

    // 등록한 service 클래스(패키지 manifest `services` — 형식 17 BytecodeClassService)를 runtime
    // 모듈 순 → 모듈 안 클래스 순으로 out 끝에 더한다(15-EI3f 19.5절 f2b-D1). 등록하지 못한
    // 클래스(등록이 실패한 모듈 — 그 실패는 등록 결과가 이미 알렸다)는 없다. 실패: 할당
    // OutOfMemory(더한 항목은 남는다).
    //
    // 사용 예(ScriptWorldSubsystem):
    //   Array<ScriptServiceClass> services(allocator);
    //   if (auto listed = runtime.ServiceClasses(services); !listed) { return listed; }
    Result<void> ServiceClasses(Array<ScriptServiceClass>& out) const noexcept;

    // handle 객체의 `$init`을 돌린다(SR-D10 — NeedsInit 클래스의 새 spawn에서만, EI3가 OnConstruct
    // 앞에서 부른다). 로드한 객체에는 부르지 않는다(값은 attach 뒤 decode가 채운다). 캡처한
    // 클래스는 할 일이 없다(Returned·0 steps). 결과는 초기화 실행 결과다(fault면 그 결과 —
    // instance는 남는다). 스크립트 instance가 없는 handle은 InvalidArgument다.
    Result<sparks::VmCallResult> Initialize(ObjectHandle handle) noexcept;

    // VM이 바꾼 스크립트 필드를 알린다(SR-D7): 통지 묶음 안에서 바뀐 객체마다 변경 표지
    // (MarkExternalWrite)와 바뀐 필드의 NotifyIfTarget을 낸다. 그 사이 파괴 요청·회수된 객체는
    // 건너뛴다. VM 실행 밖에서만 부른다(구독자가 VM을 다시 부를 수 있다 — VM 진입을 감싸는 host가
    // 진입이 끝날 때마다 부른다).
    void FlushFieldWrites() noexcept;

    // 묶음을 닫는다(ScriptRuntime 12장 15절 EI3b2 D6 — World가 끝난 뒤 ScriptWorld EndWorld가
    // 클래스 해제 앞에 부른다): VM session을 닫고(붙은 instance를 hook 없이 떼고 실행 문맥 ledger가
    // 0이 된다 — 다시 열지 않는다) host instance 표·바뀐 필드 대기열·Start 작업 목록·관찰자
    // 대기열을 비운다. 결과는 닫기 전 붙어 있던 instance 수다(World가 끝난 뒤라면 0이어야 한다 —
    // 0이 아니면 호출자가 버그 신호로 알린다). 다시 불러도 된다(0). 실패: 수명 진입 안(VM 실행 중
    // 포함) WrongContext.
    //
    // 사용 예:
    //   auto closed = runtime.CloseSession();
    //   if (closed && closed.Value() != 0) { /* Error 로그 */ }
    Result<uint32> CloseSession() noexcept;

    // World가 끝났을 때 session을 연 채로 그 World와의 묶음을 푼다(16장 20.1절 g1-D3 — travel):
    // CloseSession과 같은 host 정리를 하되 VM은 ReleaseWorldState로 엔진 객체 상태만 버리고, 문맥
    // 객체를 비운 뒤 host를 묶이지 않음으로 둔다. 모듈·클래스 등록·캡처·VM session은 남는다. 결과는
    // 떼기 전 붙어 있던 instance 수다(0이 아니면 호출자가 버그 신호로 알린다). 실패: 수명 진입 안
    // WrongContext.
    //   (void)world.Shutdown();
    //   auto released = runtime.ReleaseWorld();          // 다음 World의 BindRegistry까지 묶이지
    //   않음 (void)runtime.BindRegistry(next.Objects(), next.Access());
    Result<uint32> ReleaseWorld() noexcept;

    // 묶이지 않은 runtime을 registry에 다시 묶는다(g1-D3). registry의 TypeRegistry는 이 runtime을
    // 만든 Registry의 것이어야 한다(클래스 등록·묶음 lease가 거기 있다). 실패: 수명 진입 안
    // WrongContext, 이미 묶임·다른 TypeRegistry·붙은 instance가 남음은 InvalidArgument(원인 로그).
    Result<void> BindRegistry(ObjectRegistry& registry, const ObjectAccessContext& access) noexcept;

    // Registry에 묶였는지다(ReleaseWorld 뒤 BindRegistry 전에는 거짓).
    bool Bound() const noexcept {
        return host_.Bound();
    }

    // ---- 엔진 수명 통로(Docs/Design/ScriptRuntime/11-EI3-Plan.ko.md 14절 EI3b1b) ----
    //
    // RegisterClasses가 Sparks 클래스의 수명 칸(RuntimeExternalInstanceOps lifecycle)을 채우고,
    // 엔진 수명 dispatch(World)가 그 칸으로 Awake·Enable·Start·Tick 계열·Disable·Destroy hook을
    // 부른다. 아래 진입은 World 단계 자리(EI3a — ScriptWorld가 부른다)의 몫이다. 모두 소유
    // 스레드에서 VM 실행 밖에서 부른다 — VM 실행 중(native 호출 안)이면 WrongContext다.
    //
    // 사용 예(ScriptWorld — 한 프레임):
    //   runtime.SetStartObserver(&OnStartDone, &world);   // 정지했던 Start가 끝나면 알림
    //   (void)runtime.RunWantedStarts(paused);              // ScriptInput — 미룬 Start
    //   (void)runtime.Advance(gameDelta, uiDelta, paused);  // 정지 실행 재개 단계
    //   runtime.SettleStarts();                             // 재개로 끝난 Start를 알린다

    // 호스트 프레임의 경계를 연다(VM BeginFrame — World 프레임의 첫 스크립트 단계 ScriptInput
    // 첫머리): 그 프레임의 재개 단계 앞에서 등록한 NextTick 대기는 다음 프레임 재개 단계에서
    // 풀린다(SL 6.1절). trace 채널 script(ScriptTrace.h)가 켜져 있으면 여기서 VM 관찰을 두고
    // 카운터를 갱신하며, 꺼져 있으면 뗀다(16장 20.6절 g3-D3 — 효과는 이 프레임부터). 실패: VM 실행
    // 중 WrongContext, 닫힌 session InvalidArgument.
    Result<void> BeginFrame() noexcept;

    // 스크립트 단계를 연다(VM OpenPhase — 단계당 전달 수, 이월 항목 전달). 수명 통로가 연 단계 키를
    // 지운다(뒤의 Tick·LateTick 진입이 단계를 다시 연다). 실패는 VM OpenPhase와 같고, VM 실행
    // 중이면 WrongContext다.
    Result<void> OpenStage() noexcept;

    // 객체의 시작을 기다리던 RPC를 부른 순으로 돌린다(VM RunWaitingRpcs — 58장). World의 시작 처리
    // 바로 뒤에 부른다. 기다리는 것이 없으면 단계를 열지 않는다. 실패는 OpenStage와 같다.
    //   (void)runtime.RunWaitingRpcs();   // EngineStage::ScriptStarted
    Result<void> RunWaitingRpcs() noexcept;

    // 정지 실행 재개 단계다(VM Advance — 같은 인자). 단계 키는 OpenStage와 같이 지운다.
    Result<void> Advance(double gameDelta, double uiDelta, bool paused = false) noexcept;

    // 고정 step 재개 단계다(VM FixedStep — FixedTick 진입은 이 단계에 속한다). 단계 키는
    // OpenStage와 같이 지운다.
    Result<void> FixedStep() noexcept;

    // 미룬 Start(pause 중 Start 진입, 정지 중 비활성화)를 돌린다: paused가 아니면 Start를 원하고
    // 활성인 instance마다 Start hook을 처음부터 부른다. 단계를 열지 않는다(바깥 단계 —
    // ScriptInput). 실패: VM 실행 중 WrongContext, VM 오류는 그 오류(남은 instance는 다음 호출이
    // 잇는다).
    Result<void> RunWantedStarts(bool paused) noexcept;

    // 재개로 정지 실행이 모두 끝난 Start를 끝난 것으로 두고 관찰자에 알린다(VM 재개 진입 뒤에
    // 부른다). VM 실행 중이면 할 일이 없다.
    void SettleStarts() noexcept;

    // 물리 hook 진입이다(15장 19.9절 f3-D5 — 물리 이벤트 batch, SL 5.4절 PostPhysics 첫머리).
    // target(Sparks 클래스 객체)의 instance에 hook을 부른다: Trigger는 (other, collider),
    // Collision은 (other, hit)다 — hit는 hitType(엔진 struct `HitResult`) 값 주소이고 Collision만
    // 쓴다(VM struct 버퍼로 바꿔 넘기고 놓는다). 재진입 판정의 발행자는 other다(VM
    // RunPhysicsHook). 죽은 other·collider는 null로 넘긴다. batch는 OpenStage로 단계를 연 뒤
    // 통지마다 부른다.
    //   (void)runtime.OpenStage();
    //   auto ran = runtime.RunPhysicsHook(actor, ScriptPhysicsHook::TriggerEnter, other, box);
    //   auto hit = runtime.RunPhysicsHook(actor, ScriptPhysicsHook::CollisionEnter, other, box,
    //                                     &notice.hit, TypeIdOf<HitResult>());
    // 결과: 부르지 않았으면 거짓이다 — Sparks instance가 아님·뗀 뒤·꺼짐(Enable 전·Disable 뒤 —
    // handler 연결이 꺼지는 것과 같다, SL 5.5절)·파괴 대기(PendingDestroyHookSkips에 센다). hook
    // fault는 handler fault처럼 기록만 한다(VM — 참). 실패: VM 실행 중 WrongContext, 다른
    // Registry의 handle WrongContext, Collision인데 hit가 없으면 InvalidArgument, hit 변환 실패는
    // 그 오류(ScriptHost::StructValueToVm), VM 오류는 그 오류.
    Result<bool> RunPhysicsHook(ObjectHandle target, ScriptPhysicsHook hook, ObjectHandle other,
                                ObjectHandle collider, const void* hit = nullptr,
                                TypeId hitType = TypeId{}) noexcept;

    // host 정의 이벤트 발행이다(15장 19.14절 f3e-D3 — ScriptWorld 물리 batch의 Actor 이벤트).
    // publisher를 발행자로 VM Emit(host 진입 — 바로 전달)을 부른다. objects는 정의의 객체 인자(정의
    // 순 — 죽은 객체는 null로 넘긴다), value·valueType은 정의에 struct 인자가 있을 때만 그 C++ 값과
    // 타입이다(VM 버퍼로 바꿔 넘기고 놓는다).
    //   const ObjectHandle objects[] = {notice.otherActor, notice.myComponent};
    //   auto emitted = runtime.EmitHostEvent(triggerEntered, notice.actor, objects);
    // 결과: 발행하지 않았으면 거짓이다 — 어느 모듈도 그 이벤트를 묶지 않았거나 publisher를 듣는
    // 이가 없다(인자를 만들지 않는다). handler fault는 기록만 한다(참). 실패: VM 실행 중
    // WrongContext, 다른 Registry의 handle WrongContext, 번호 범위 밖·객체 인자 수·struct 값의
    // 유무나 타입이 정의와 다름 InvalidArgument, struct 변환 실패는 그 오류, VM 오류는 그 오류.
    Result<bool> EmitHostEvent(uint32 event, ObjectHandle publisher,
                               Span<const ObjectHandle> objects, const void* value = nullptr,
                               TypeId valueType = TypeId{}) noexcept;

    // 지금 모듈들을 import하는 코드(인자 없는 함수 하나 — sparks::SnippetCompiler)를 링크해 한 번
    // 돌린다(Docs/Design/SparksRelease.ko.md 8.3절). 모듈 목록과 reload에는 들어가지 않는다.
    // 권한은 부르는 쪽이 먼저 본다(ScriptHost::CheckModuleAccess). instructions는 명령 수
    // 상한이다(0은 안 된다). fault와 실패한 `try`는 실패가 아니라 out의 상태이고, 그때까지 한
    // 쓰기는 남는다. 코드는 VM이 가리키는 동안(발행 큐, 떼어 낸 실행) runtime이 쥐고, 다음
    // RunSnippet이나 프레임 끝에 놓는다.
    //
    // 사용 예:
    //   ScriptSnippetOutcome outcome(allocator);
    //   auto ran = runtime.RunSnippet(Move(code), 1000000, outcome, reason);
    //
    // 실패(reason에 영어 한 줄, 아무것도 돌지 않았다): 수명 진입 안(InEntry)이나 편집 World
    // WrongContext, code가 함수 하나가 아니거나 instructions가 0이면 InvalidArgument, 아직 쥔
    // 코드가 MaxHeldSnippets개면 CapacityExceeded, 링크와 import 풀기의 거부는 그 오류, 할당 실패
    // OutOfMemory(돌던 중일 수 있다).
    static constexpr usize MaxHeldSnippets = 16;
    Result<void> RunSnippet(UniquePtr<sparks::BytecodeModule> code, uint64 instructions,
                            ScriptSnippetOutcome& out, StringBuilderBase& reason) noexcept;

    // 아직 쥔 RunSnippet의 코드 수다.
    usize HeldSnippets() const noexcept {
        return snippets_.Size();
    }

    // 엔진이 보류 중인(통로가 Pending을 돌려준) Start가 끝났을 때 불릴 콜백이다(끝남·fault
    // 격리·다시 돌린 Start의 즉시 끝). 바깥 진입이 끝날 때 VM 실행 밖에서 handle마다 한 번 부른다 —
    // World가 CompleteExternalStart로 보류를 푼다. user는 콜백의 문맥이다(observer가 null이면
    // 알리지 않는다).
    using StartObserver = void (*)(void* user, ObjectHandle handle) noexcept;
    void SetStartObserver(StartObserver observer, void* user) noexcept {
        startObserver_ = observer;
        startObserverUser_ = user;
    }

    // 객체의 Start hook을 부르기 바로 앞에 불릴 콜백이다. pause로 미룬 Start는 실제로 부를 때
    // 알린다. World가 BeginExternalStart로 잇는다. 콜백은 VM을 부르거나 instance를 붙이고 떼지
    // 않아야 한다. observer가 null이면 알리지 않는다.
    void SetStartBeginObserver(StartObserver observer, void* user) noexcept {
        startBeginObserver_ = observer;
        startBeginObserverUser_ = user;
    }

    // VM이 Tick을 멈췄거나(Tick 계열 hook fault) 격리한 instance(stopped 참), 그리고 reload가 Tick
    // 중지를 푼 instance(stopped 거짓)의 엔진 객체를 알릴 콜백이다(ScriptRuntime 12장 15절 EI3b2
    // D5·28장 32.4절 a-D7 — World가 그 객체의 외부 Tick 등록을 빼거나 되살린다). stopped는 알릴
    // 때의 VM 상태다. 바깥 진입이 끝날 때(필드 통지·Start 관찰자 뒤, 경계 end 앞)와 ReloadModules
    // 끝에 VM 실행 밖에서 handle마다 부른다. 같은 객체를 같은 상태로 다시 알릴 수 있다(VM 기록이
    // 넘쳐 붙은 instance를 모두 훑은 경우 — 받는 쪽은 이미 그 상태인 객체를 그대로 둔다). 이미
    // 파괴된 객체의 handle일 수 있다. 콜백은 VM을 부르거나 instance를 붙이고 떼지 않아야 한다.
    // observer가 null이면 알리지 않는다(기록은 버린다).
    //
    // 사용 예(ScriptWorld):
    //   runtime.SetTickStateObserver(
    //       [](void* world, ObjectHandle handle, bool stopped) noexcept {
    //           World& target = *static_cast<World*>(world);
    //           (void)(stopped ? target.StopExternalTicks(handle)
    //                          : target.RestoreExternalTicks(handle));
    //       },
    //       &world);
    using TickStateObserver = void (*)(void* user, ObjectHandle handle, bool stopped) noexcept;
    void SetTickStateObserver(TickStateObserver observer, void* user) noexcept {
        tickStateObserver_ = observer;
        tickStateObserverUser_ = user;
    }

    // R2 reload가 엔진 객체의 TypeSchema revision을 바꾼 직후 그 객체를 알릴 콜백이다(29장 32.9절
    // b2-D2 — World가 수명 hook 비트·`@tick` 기본값을 새 revision에 맞추고 Tick을 다시 등록한다).
    // reload의 즉시 교체와 프레임 끝(NotifyFrameEnd)의 교체 대기 처리에서 객체마다 한 번, VM 실행
    // 밖에서 부른다. previous는 교체 직전 객체 revision의 클래스 Tick 기본값이다. hook·`@tick`이
    // 같아도 부른다(받는 쪽이 캐시한 함수표를 새로 읽는다). 콜백은 VM을 부르거나 instance를 붙이고
    // 떼지 않아야 한다. observer가 null이면 알리지 않는다.
    //
    // 사용 예(ScriptWorld):
    //   runtime.SetRevisionObserver(
    //       [](void* world, ObjectHandle handle, const ExternalTickDefaults& previous) noexcept {
    //           (void)static_cast<World*>(world)->ApplyExternalRevision(handle, previous);
    //       },
    //       &world);
    using RevisionObserver = void (*)(void* user, ObjectHandle handle,
                                      const ExternalTickDefaults& previous) noexcept;
    void SetRevisionObserver(RevisionObserver observer, void* user) noexcept {
        revisionObserver_ = observer;
        revisionObserverUser_ = user;
    }

    // 편집 모드다(Docs/Design/ScriptRuntime/35-EI6f.ko.md 32.104절 f3-D10 — 레벨 편집 World에
    // 묶인 runtime). 켜져 있으면 외부 수명 진입은 새 객체의 생성 초기화(필드 초기화자·`$init`)만
    // 돌리고 수명 hook(Awake·Enable·Start·Tick 계열·Disable·Destroy)은 부르지 않는다(UE 편집
    // World의 Actor도 BeginPlay·Tick이 없다). Destroy는 hook 없이 instance를 뗀다. 묶는 쪽
    // (ScriptSession)이 runtime을 만들 때와 다시 묶을 때 World 종류로 정한다(32.106절). 클래스의
    // hook 표지(Tick 계열 포함)는 바꾸지 않는다 — 형은 다시 묶기(travel)를 넘어 남으므로 모드마다
    // 줄일 수 없고, 편집 World의 진입은 Done만 돌려준다.
    //
    // 켜져 있으면 VM 밖에서 온 재정의 호출은 C++ 구현이 돈다. 레벨 편집 World(World)는 에디터가
    // EditorScriptScope를 연 동안만 받고, 임시 Registry(Detached)는 받지 않는다(55장 55.3절).
    // 스크립트의 spawn은 거부하고, session의 시계를 멈춘다(VmSession::SetClockStopped).
    void SetEditMode(ScriptEditMode mode) noexcept {
        editMode_ = mode;
        session_.SetClockStopped(EditMode());
        host_.SetWatchesFieldWrites(EditMode());
    }

    // SetEditMode로 정한 값이다.
    ScriptEditMode CurrentEditMode() const noexcept {
        return editMode_;
    }

    bool EditMode() const noexcept {
        return editMode_ != ScriptEditMode::None;
    }

    // R3 reload의 재생성 처리기다(30장 32.40절 c4-D4·32.42절 c4b-D4 — ScriptRegeneration.h).
    // 기반 클래스나 엔진 객체 배치가 바뀐 클래스에 객체가 있을 때, 처리기가 있고 편집 데이터
    // 빌드이고 공유 요청(ScriptTypeShare::ReloadModules)이 아니면 reload가 그 객체들을 새로 만든다.
    // 아니면 그 reload는 Unsupported이고 이유에 빠진 조건이 붙는다. null이면 뗀다. handler는 떼기
    // 전까지 살아야 한다.
    //
    // 사용 예(ScriptWorld — World에 묶을 때 두고 풀 때 뗀다):
    //   runtime.SetRegenerationHandler(&worldRegeneration);
    //   ...
    //   runtime.SetRegenerationHandler(nullptr);
    void SetRegenerationHandler(ScriptRegenerationHandler* handler) noexcept {
        regenerationHandler_ = handler;
    }

    // 지금 단 재생성 처리기다(없으면 nullptr). 감싸는 처리기(예: 시험의 기록 처리기)가 안쪽으로
    // 넘길 때 쓴다 — 감싼 처리기를 떼기 전에 이 처리기로 되돌린다.
    ScriptRegenerationHandler* RegenerationHandler() const noexcept {
        return regenerationHandler_;
    }

    // 바깥 수명 진입의 경계를 host에 알린다(ScriptRuntime 12장 15절 EI3b2 D2 — World 변경 지연):
    // 가장 바깥 진입(수명 통로·OpenStage·Advance·FixedStep·RunWantedStarts·SettleStarts)이 시작할
    // 때 begin, 그 진입이 끝난 뒤(필드 통지·Start 관찰자까지 끝나고 진입 표지를 내린 뒤) end를
    // 부른다. begin을 부른 진입에만 end를 부른다(진입 중에 바꿔도 짝이 맞는다). 둘은 함께 두거나
    // 함께 비운다(null — 알리지 않는다). 콜백은 VM을 다시 부르지 않아야 한다(end는 World가 지연
    // 변경을 적용하는 자리라 엔진 hook이 돌 수 있다 — 그 hook의 새 진입은 새 바깥 진입이다).
    //
    // 사용 예(ScriptWorld):
    //   runtime.SetEntryBoundary(
    //       [](void* world) noexcept { static_cast<World*>(world)->BeginScriptEntry(); },
    //       [](void* world) noexcept { static_cast<World*>(world)->EndScriptEntry(); }, &world);
    using EntryBoundary = void (*)(void* context) noexcept;
    void SetEntryBoundary(EntryBoundary begin, EntryBoundary end, void* context) noexcept {
        entryBegin_ = begin;
        entryEnd_ = end;
        entryContext_ = context;
    }

    // 수명 진입 안인지다: VM 실행 중이거나 바깥 진입(자리 콜백·통로 진입과 그 끝의 통지·관찰자)이
    // 아직 끝나지 않았다. 그 안에서는 모듈 더하기·클래스 등록을 하지 않는다(ScriptWorld가 거부한다
    // — 등록이 공유 실행 문맥을 쓴다).
    bool InEntry() const noexcept {
        return lifecycleDepth_ != 0 || session_.Running();
    }

    // 수명 통로가 연 스크립트 단계 수다(진단 — 같은 프레임·phase·hook 종류의 진입은 한 단계다).
    uint64 LifecycleStagesOpened() const noexcept {
        return stagesOpened_;
    }

    // 파괴 대기 객체라 VM을 부르지 않은 수명 hook 수다(진단 — Disable·Destroy 밖의 hook, 12장 15절
    // b2-D7).
    uint64 PendingDestroyHookSkips() const noexcept {
        return pendingHookSkips_;
    }

    // 엔진 Event session 구독 칸 수다(13장 d1-D4 — (발행자, 이벤트)마다 하나, 구독 중·수리 대기·
    // 계약 위반으로 멈춤을 모두 센다. 진단 — 연결이 모두 지워지면 0).
    usize EngineEventSubscriptions() const noexcept;
    // 그중 수리 대기(엔진 항목 없음 — 다음 스크립트 단계 경계에 다시 구독하거나 정리) 칸 수다.
    uint32 EngineEventRepairs() const noexcept;
    // 그중 엔진 값 Changed 감시 칸 수다(18절 e1-D4 — (발행자, 감시 필드)마다 하나, 칸마다 값 사본을
    // 쥔다 — CN-D21 비용 진단).
    uint32 EngineWatchSlots() const noexcept;
    // 전달하지 못하고 버린 엔진 Event 발행 수다(누적 — 인자 변환 실패와 VM 상한·inbox 옮기기
    // 실패, 13장 d1-D5).
    uint64 DroppedEngineEvents() const noexcept;

private:
    friend struct detail::ScriptClassOps;
    friend struct detail::ScriptEventOps;
    friend struct detail::ScriptVirtualOps;
    friend struct ScriptLifecycleEntry;
    friend class ScriptTypeShare;

    // 붙은 instance의 host 상태다(VM Ref 값으로 찾는다): 클래스 기록, 바뀐 필드(attach 때 그 클래스
    // 사슬의 필드 수만큼 잡는다 — hook은 할당하지 않는다), 대기열에 있는지.
    // Start 상태(14절 EI3b1b): 없음 → Wanted(돌려야 함) → Running(Start의 정지 실행이 남음) → Done.
    enum class StartState : uint8 {
        None,
        Wanted,
        Running,
        Done
    };

    struct InstanceState {
        explicit InstanceState(Allocator& allocator) noexcept : dirty(allocator) {
        }

        detail::ScriptClassRecord* record = nullptr;
        ObjectHandle object;
        Array<Guid> dirty;
        bool queued = false;
        // 수명 통로(14절 EI3b1b): Start 상태, 엔진이 Start를 보류 중인지(Pending을 받았다), 통로
        // Enable이 끝났고 Disable 전인지, Start 작업 목록 자리(없으면 NoStartSlot).
        StartState start = StartState::None;
        bool startHeld = false;
        bool enabled = false;
        uint32 startSlot = NoStartSlot;
        // 노출 이벤트 상태 블록(13장 17.4절 — 첫 구독·바인딩에 만들고 ForgetInstance가 Clear·
        // 해제한다, 없으면 null). 이동해도 블록 주소는 그대로다.
        detail::ScriptEventBlock* events = nullptr;
        // R3 재생성 집합에 들었는지다(30장 32.46절 c4d-D4 — 집합 검사를 instance 표 한 번으로).
        bool regenerating = false;
        // 재생성이 `$init`과 값 복원을 이미 했는지다(c4d-D3 — Awake의 Initialize가 다시 돌리지
        // 않는다).
        bool initialized = false;
        // 끝까지 돌지 못한 재정의 호출 수다(OverrideFailures).
        uint32 overrideFailures = 0;
    };

    static constexpr uint32 NoStartSlot = NumericLimits<uint32>::Max();

    // 수명 통로(ScriptRuntimeLifecycle.cpp — 등록이 lifecycle 칸에 싣는다).
    Result<ExternalLifecycleOutcome> RunLifecycle(ObjectHandle handle,
                                                  const ExternalLifecycleCall& call) noexcept;
    // 재정의 호출 통로다(44장 33.10절 d-D6 — 등록이 invoke 칸에 싣는다). record는 handle의
    // Registry를 묶은 이 runtime의 기록이고, function은 재정의한 엔진 함수 ID, frame은 생성 대리가
    // 만든 호출 frame이다. called 거짓이면 reason이 원인이고 C++ 구현이 돈다.
    ExternalInvokeOutcome InvokeOverride(detail::ScriptClassRecord& record, ObjectHandle handle,
                                         const Guid& function, void* frame) noexcept;
    // InvokeOverride의 몸통이다(실패를 세지 않는다).
    ExternalInvokeOutcome RunOverride(detail::ScriptClassRecord& record, ObjectHandle handle,
                                      const Guid& function, void* frame) noexcept;
#if ROCKS_WITH_EDITOR_DATA
    // `@editorButton` 함수를 부른다(55장 55.4절 13b-D5 — 등록이 pressButton 칸에 싣는다). record는
    // handle 실제 클래스의 기록이고 function은 사슬의 어느 클래스가 선언한 FunctionId이거나
    // 스크립트가 재정의한 엔진 함수의 ID다(C++이 선언한 버튼). 재정의가
    // 있으면 가장 파생된 것이 돈다. 편집 모드의 판정은 재정의 호출과 같다(13a-D1).
    EditorButtonOutcome PressEditorButton(detail::ScriptClassRecord& record, ObjectHandle handle,
                                          const Guid& function) noexcept;
#endif
    // Start hook을 처음부터 돌리고 Start 상태를 정한다(끝났고 엔진이 보류 중이면 관찰자 대기열).
    Result<void> RunStart(uint64 vm, uint32 instance, InstanceState& state) noexcept;
    // Start 상태를 바꾸고 작업 목록(Wanted·Running만)을 맞춘다.
    void SetStart(uint64 vm, InstanceState& state, StartState next) noexcept;
    // 수명 통로가 연 단계 키와 다르면 단계를 연다(Start·Tick·LateTick 진입).
    Result<void> OpenLifecycleStage(const ExternalLifecycleCall& call) noexcept;
    // instance의 host 상태(대기열·작업 목록·관찰자 대기열)를 지우고 VM instance를
    // 뗀다(Destroy·spawn 실패·release).
    void ForgetInstance(uint64 vm) noexcept;
    // BeginSpawnScope·BeginEngineSpawn의 공통이다(생성 수를 세지 않고 범위만 연다).
    Result<uint64> OpenSpawnScope() noexcept;
    // instance의 이벤트 블록을 Clear하고 해제한다(논리 파괴 — ED8, 그 블록이 발행 중이면 해제는 그
    // 발행 끝으로 미룬다 — 13장 17.4절).
    void ForgetInstanceEvents(InstanceState& state) noexcept;
    // 바깥 진입 끝: 필드 통지(FlushFieldWrites) 뒤 관찰자 대기열을 비운다.
    void EndLifecycleEntry() noexcept;
    // VM 상태 변화 기록을 꺼내 Tick 중지 관찰자에 알린다(넘쳤으면 instance 표를 훑는다).
    void NotifyTickStates() noexcept;

    static void OnScriptFieldWritten(void* context, uint64 handle, Guid fieldId) noexcept;
    // host 엔진 Event 연결 통지(13장 d1-D3)를 구독 표로 넘긴다(표는 처음 연결에서 만든다).
    static Result<void> EventLinkConnected(void* context, uint64 publisher,
                                           uint64 binding) noexcept;
    static void EventLinkDisconnected(void* context, uint64 publisher, uint64 binding) noexcept;
    // 스크립트 단계의 VM 진입 앞에서 구독 수리를 한다(13장 d1-D4).
    void BeginEventStage() noexcept;
    // VM 조각 끝이다: 조각 동안 바뀐 엔진 값의 Changed를 판정한다(18절 e1b).
    static void FragmentEnded(void* context, bool suppressed) noexcept;
    // 레코드 대조(SR-D13 — 11절): handle의 스크립트 필드가 레코드와 다른지(필드 원인 로그)와,
    // 등록 끝의 탐침 객체 대조(다르면 reason과 InvalidArgument).
    Result<bool> DiffersFromDefaults(const detail::ScriptClassRecord& record,
                                     ObjectHandle handle) noexcept;
    Result<void> ProbeDefaults(const detail::ScriptClassRecord& record,
                               StringBuilderBase& reason) noexcept;
    // 이 호출이 등록한 first번째부터의 클래스를 되돌린다(RegisterClasses 실패).
    void RollbackClasses(usize first) noexcept;
    // first 뒤에 등록한 Sparks enum을 역순으로 해제한다(12절 EI2f8e2).
    void RollbackEnums(usize first) noexcept;
    // first 뒤에 등록한 Sparks struct를 역순으로 해제하고 host 배치를 은퇴시킨다(12절 EI2f8e3d).
    void RollbackStructs(usize first) noexcept;
    // VM에서 모두 뗀 뒤 host instance 표·대기열·Start 작업 목록·관찰자 대기열을 비운다
    // (CloseSession·ReleaseWorld — 이벤트 블록을 먼저 놓는다).
    void ClearInstanceTables() noexcept;
    // 마지막으로 넣은 모듈의 기록을 놓는다(16장 20.3절 g2-D5 — 마지막 제공이면 해제, 아니면 넘기기
    // 또는 버리기). 해제 실패(Busy)는 원인 로그와 함께 돌아간다(다시 부르면 잇는다).
    Result<void> LeaveModule() noexcept;
    // 공유 객체가 쥔 모듈 등록 기록을 TypeRegistry에서 푼다(등록 runtime이 먼저 떠난 모듈의 마지막
    // 제공 runtime이 부른다). phase는 0 클래스·1 struct·2 enum이다.
    Result<void> UnregisterOrphans(detail::ScriptSharedModule& module, uint32 phase) noexcept;

    // 기록의 초기값을 그 기록의 모듈로 다시 캡처한다(32.7절 b-D5 4). 실패는 원인을 남기고 새 객체가
    // `$init`을 돌린다.
    void RecaptureInitialValues(detail::ScriptClassRecord& record) noexcept;
    // 소유 component 필드를 캡처 초안에 다시 맞춘다(32.31절 c1-D2). 필드의 주인 클래스를 기록의
    // 모듈로 찾으므로 reload가 모든 기록을 새 모듈로 옮긴 뒤에 부른다. 실패는 원인을 남기고, 그
    // 클래스 spawn이 거부한다(인자 없이 만들지 않는다).
    void MatchOwnedComponents(detail::ScriptClassRecord& record) noexcept;
    // 참조가 없어진 옛 revision을 놓고 그 수를 돌려준다(32.4절 a-D5 — reload 끝과 NotifyFrameEnd).
    uint32 ReleaseRetired() noexcept;
    // TypeRegistry가 회수한 revision의 옛 클래스 기록을 놓는다(32.7절 b-D6 — 해제가 미뤄진 지운
    // 클래스는 먼저 다시 해제한다). reload 끝과 NotifyFrameEnd가 CollectRetired 뒤에 부른다.
    void ReleaseRetiredClasses() noexcept;
    // 교체 대기 객체의 revision 교체를 다시 한다(32.7절 b-D5 5 — NotifyFrameEnd).
    void RetryReplacements() noexcept;
    // 재시도가 revision을 바꾼 객체의 클래스를 retriedTypes_에 (없으면) 더한다(rm-D2).
    void NoteRetriedType(TypeId type) noexcept;
    // 값 타입 준비(32.15절 b4b-D3 — ScriptReloadValues.cpp): 바뀐·새·없어진 Sparks enum·struct
    // 선언과 그것을 쓰는 struct를 정하고, 바뀐·새 선언을 revision 모드로 등록한다(실패면 한 것을
    // 되돌린다). 바뀐 것이 없으면 아무것도 하지 않는다.
    Result<void> StageValueTypes(Span<const uint8> r2,
                                 Span<sparks::VmLinkedModule* const> linkedFor,
                                 detail::ScriptValueRevision& revision,
                                 StringBuilderBase& reason) noexcept;
    // 준비한 값 타입을 등록 역순으로 되돌린다(b4b-D6 — 클래스 되돌리기·준비 버림 뒤). 실패는 Fatal.
    void UndoValueTypes(detail::ScriptValueRevision& revision) noexcept;
    // 확정 자리(새 선언·retired 목록)를 잡는다(b4b-D4).
    bool ReserveValueTypes(const detail::ScriptValueRevision& revision) noexcept;
    // 준비한 기록을 지금 기록으로 바꾸고 없어진 선언을 지운다(b4b-D4 — 실패하지 않는다).
    void CommitValueTypes(detail::ScriptValueRevision& revision) noexcept;
    // TypeRegistry가 회수한 revision의 옛 enum·struct 기록을 놓는다(b4b-D5 — 해제가 미뤄진 지운
    // 선언은 먼저 다시 해제한다). 기록을 놓으면 다시 회수해 사슬을 따라간다.
    void ReleaseRetiredValues() noexcept;
    // 끝 정리 뒤에도 해제를 기다리는 지운 값 타입마다 원인을 남긴다(무언가 아직 쥔다 — 32.26절).
    void LogHeldRetiredValues() const noexcept;
    // 값 타입 준비 안에서 클래스 기록 record가 바뀐·없어진 값 타입을 쓰는지다(필드·이벤트 매개변수
    // 대상 — 32.15절 b4b-D3).
    bool UsesRevisedValueTypes(const detail::ScriptClassRecord& record,
                               const detail::ScriptValueRevision& revision) const noexcept;
    // 객체 하나를 revision으로 바꾸고 revision 관찰자에 알린다(32.9절 b2-D2 — 교체 직전 revision의
    // Tick 기본값을 먼저 읽는다). 오류는 조회·ReplaceRevision의 것이다.
    Result<void> ReplaceObjectRevision(ObjectHandle object, const TypeLease& revision) noexcept;
    // R2 reload(32.7절 b-D2–b-D5 — ScriptReload.cpp): 등록 서명이 바뀐 모듈 표시 r2와 묶음 새
    // revision linkedFor(묶음 밖은 null)로 클래스를 준비·적용·확정한다. plan 세우기·VM 적용도 한다.
    // 공유 요청(32.22절 b5-D3)이면 step이 있고 joins가 모듈마다 합류인지다(VM 적용 진행 문이 다음
    // runtime을 부른다). dropped는 모듈마다 지울 모듈인지다(32.26절 b6-D3 — 클래스·선언
    // enum·struct를 모두 지우고 VM 모듈을 뺀다). regeneration이 있으면 R3 재생성을 받는다(32.42절
    // c4b-D2 — 집합·값 보관·옛 객체 종료까지 채운다, 새 객체는 호출자가 FinishRegeneration으로).
    Result<void> ReloadClasses(Span<const uint8> r2, Span<sparks::VmLinkedModule* const> linkedFor,
                               Span<const sparks::VmReloadModule> pairs,
                               sparks::VmReloadExecutions executions, ScriptReloadReport& report,
                               StringBuilderBase& reason, const detail::ScriptReloadStep* step,
                               Span<const uint8> joins, Span<const uint8> dropped,
                               detail::ScriptRegeneration* regeneration) noexcept;
    // R3 재생성 시작(ScriptReloadRegenerate.cpp — 32.42절 c4b-D2): 처리기 Capture → 객체마다 VM 값
    // 보관 → End → 아직 붙은 instance를 ForgetInstance. End 전 실패는 보관을 놓고 처리기를 Reset한
    // 거부(reason과 오류)다. End 뒤에는 work.ended가 참이다.
    Result<void> BeginRegeneration(detail::ScriptRegeneration& work,
                                   StringBuilderBase& reason) noexcept;
    // R3 재생성 끝(32.42절 c4b-D3): 객체마다 Spawn → VM 값 복원 → 모두 Restore → 참조 교체 →
    // 객체마다 Finish → Reset. 객체 하나의 실패는 그 객체만 잃는다(Discard·Error 로그). report가
    // 있으면 regenerated·regenerationLost·regenerationValues를 채운다(되살리기는 null — Warning
    // 로그).
    void FinishRegeneration(detail::ScriptRegeneration& work, ScriptReloadReport* report) noexcept;
    // 시작 전에 접은 재생성의 보관을 놓고 처리기를 Reset한다(아무것도 끝내지 않았다).
    void DropRegeneration(detail::ScriptRegeneration& work) noexcept;
    // 마지막 재생성 결과를 비운다(reload 시작·ReleaseWorld — 32.80절 c6c-D1).
    void ClearRegenerationOutcome() noexcept;
    // reload 시작: 마지막 재생성 결과와 revision을 바꾼 클래스 목록을 비운다(32.102절 f3-D6).
    void ClearReloadOutcome() noexcept;
    // work의 최종 쌍과 짝 없이 끝난 옛 객체를 마지막 재생성 결과로 둔다(FinishRegeneration의 생성
    // 끝 뒤 — c6c-D2). 할당 실패면 비운 채 incomplete와 Error 로그다.
    void RecordRegenerationOutcome(const detail::ScriptRegeneration& work) noexcept;
    // 재생성 집합에 넣을 뿌리다(32.47절 c5-D2): 선언 subobject(출처 ClassSubobject)면 Outer 사슬을
    // 출처가 ClassSubobject가 아닌 첫 객체까지 올라간다. 아니면 object 자신이다.
    Result<ObjectHandle> RegenerationRoot(ObjectHandle object) noexcept;
    // 뿌리 item.old의 선언 subobject 부분 목록을 채우고 이 runtime의 Sparks 부분 instance에
    // 재생성 표지를 켠다(c5-D3). 실패(할당·읽기)는 표지를 켠 부분까지 item에 남긴다(호출자가
    // DropRegeneration으로 지운다).
    Result<void> ListRegenerationParts(detail::ScriptRegenerationItem& item) noexcept;
    // item.parts의 cursor부터 각 부분의 선언 subobject를 너비 우선으로 잇는다(표지는 위와 같다).
    Result<void> ExpandRegenerationParts(detail::ScriptRegenerationItem& item,
                                         usize cursor) noexcept;
    // owner의 선언 subobject를 parent 부분 아래로 item.parts에 더한다(한 단계).
    Result<void> AppendDeclaredParts(detail::ScriptRegenerationItem& item, ObjectHandle owner,
                                     uint32 parent) noexcept;
    // 재생성 집합의 item마다 처리기의 실행 중 부분을 부분으로 더한다(32.62절 c5c3-D2): 자기
    // item이던 부분은 집합에서 빼 옮기고, 더한 부분의 선언 subobject를 잇는다. 실패는 reason과
    // 오류다(표지를 켠 것은 work에 남는다 — 호출자의 거부 정리가 지운다).
    Result<void> AbsorbRuntimeParts(detail::ScriptRegeneration& work,
                                    StringBuilderBase& reason) noexcept;
    // 새 뿌리 item.fresh의 선언 subobject를 옛 부분과 짝 짓고 Sparks 부분의 VM 값을 되쓴다(c5-D4).
    // 짝은 pairs에 더하고(예약했다) 버린 부분은 dropped에, 만들지 못한 부분은 lostParts에 센다.
    // 부분 하나의 실패는 그 값만 잃는다(보관 필드 수를 values.lost에 더한다 — 32.74절 c5e6-D2).
    void CarryRegenerationParts(detail::ScriptRegenerationItem& item,
                                Array<ScriptRegenerationPair>& pairs,
                                sparks::VmRestoreReport& values, uint32& dropped,
                                uint32& lostParts) noexcept;
    // ReloadModules의 본문이다. step이 있으면 공유 요청의 사슬 자리다(32.22절 b5-D3): 거부 로그와
    // 끝 정리(SettleReload)는 요청이 맡고, 바뀐 것이 없어도 다음 runtime을 부른다.
    Result<ScriptReloadReport> ReloadModulesIn(Span<const sparks::BytecodeModule* const> modules,
                                               sparks::VmReloadExecutions executions,
                                               StringBuilderBase& reason,
                                               const detail::ScriptReloadStep* step) noexcept;
    // VM 적용 진행 문(context는 detail::ScriptReloadStep)이다: 사슬의 다음 runtime을
    // reload한다(마지막 이면 None).
    static ErrorCode ProceedReload(void* context) noexcept;
    // reload 끝 정리다(옛 revision·기록 놓기, Tick·Start 알림 — 32.4절 a-D5, 32.9절 b2-D4).
    // revised는 TypeRegistry revision을 바꿨을 수 있는지다(회수와 옛 기록 놓기).
    void SettleReload(ScriptReloadReport& report, bool revised) noexcept;
    // id 타입의 TypeRegistry 등록을 쥔 기록을 찾는다(32.22절 b5-D4 — 이 runtime, 공유 객체의 다른
    // runtime, 고아 순). 없으면 거짓이다(계약 위반).
    bool FindHolder(TypeId id, detail::ScriptHolderKind kind,
                    detail::ScriptRegistrationHolder& out) noexcept;
    // 확정에서 lead의 새 기록이 등록을 넘겨받는다(b5-D4): 고아 보유 기록은 이 runtime의 retired
    // 목록으로 옮기고(옛 revision — 그 함수표 context다, 회수되면 놓는다), 다른 runtime의 기록은
    // 등록 표지를 내린다. 자기 기록은 할 일이 없다. retired 자리는 미리 잡았다.
    void AdoptHolder(const detail::ScriptRegistrationHolder& holder, detail::ScriptHolderKind kind,
                     uint32 revision) noexcept;

    Allocator* allocator_;
    // 만든 Registry의 TypeRegistry다(BindRegistry가 같은지 본다 — 클래스 등록이 여기 있다).
    TypeRegistry* types_ = nullptr;
    // 자기 전용 공유 객체(생성 인자가 null일 때 쓴다)와 쓰는 공유 객체·그 안의 자리, 공유 클래스
    // 번호마다 이 runtime의 기록(없으면 null — 16장 20.3절 g2-D3)이다.
    ScriptTypeShare ownShare_;
    ScriptTypeShare* share_ = nullptr;
    uint16 shareSlot_ = NoScriptTypeShareSlot;
    Array<detail::ScriptClassRecord*> shared_;
    // 넣은 모듈마다 그 기록 끝 자리(classes_·structs_·enums_)와 공유 모듈 항목(경로 없는 모듈은
    // null — 공유하지 않는다), 이 runtime이 등록 runtime인지다(16장 20.3절 g2-D5 — 떠날 때 역순).
    struct RegisteredModule {
        detail::ScriptSharedModule* shared = nullptr;
        usize classEnd = 0;
        usize structEnd = 0;
        usize enumEnd = 0;
    };
    Array<RegisteredModule> registeredModules_;
    // RegisterClasses가 합류 중인지다(g2-D4 — 등록 단계가 TypeRegistry 등록을 건너뛴다).
    bool joining_ = false;
    // reload가 추가 모듈을 등록하는 중인지다(32.26절 b6-D2 — 탐침 대조를 하지 않는다, 32.8절).
    bool reloadRegistering_ = false;
    // 묶음 등록 중인지다(34장 32.92절 e-D8 — 탐침 대조는 묶음을 모두 등록한 뒤에 한다).
    bool groupRegistering_ = false;
    // 이번 등록의 탐침 객체 하나를 회수하지 못했는지다(34장 32.92절 e-D8 리뷰 S3 — 그 타입은 객체가
    // 남아 등록을 되돌릴 수 없으므로 남은 탐침 대조를 건너뛰고 되돌리지 않는다).
    bool probeHeld_ = false;
    // 탐침 주입(시험 전용)과 InjectProbe 뒤 대조한 탐침 수다.
    uint32 probeInjectAt_ = 0;
    ProbeInjection probeInjection_ = ProbeInjection::None;
    uint32 probeCount_ = 0;
    // 마지막 AddModule·AddModules가 더한 묶음이다(RemoveAddedModules의 계약 확인 — 시작 모듈
    // 번호·수, 그 호출 앞뒤의 host 묶음·클래스 ID 수).
    struct AddedGroup {
        usize begin = 0;
        usize count = 0;
        usize bindingsBefore = 0;
        usize scriptClassesBefore = 0;
        usize bindingsAfter = 0;
        usize scriptClassesAfter = 0;
    };
    AddedGroup lastAdded_;
    ScriptHost host_;
    Array<UniquePtr<sparks::VmLinkedModule>> modules_;
    // reload로 바뀐 옛 revision이다(32.4절 a-D5 — VM과 클래스 기록의 캡처가 참조하지 않으면
    // ReleaseRetired가 놓는다).
    Array<UniquePtr<sparks::VmLinkedModule>> retired_;
    // RunSnippet이 돌린 코드와, 그 링크가 더한 host 묶음의 구간이다. link가 code를 가리킨다.
    struct Snippet {
        UniquePtr<sparks::BytecodeModule> code;
        UniquePtr<sparks::VmLinkedModule> link;
        usize bindingsBegin = 0;
        usize bindingsEnd = 0;
    };
    Array<Snippet> snippets_;
    // VM이 더는 가리키지 않는 코드를 놓는다.
    void ReleaseSnippets() noexcept;
    // 링크한 코드를 부르고 끝을 out에 적는다.
    Result<void> CallSnippet(const sparks::VmLinkedModule& link, uint64 instructions,
                             ScriptSnippetOutcome& out) noexcept;
    // R2 reload가 바꾸거나 지운 옛 클래스 기록과 그 TypeSchema revision이다(32.7절 b-D6 —
    // TypeRegistry가 그 revision을 회수하면 놓는다). unregister는 해제가 Busy로 미뤄진 지운
    // 클래스다.
    struct RetiredClass {
        UniquePtr<detail::ScriptClassRecord> record;
        uint32 revision = 0;
        bool unregister = false;
    };
    Array<RetiredClass> retiredClasses_;
    // R2 reload가 바꾸거나 지운 옛 Sparks enum·struct 기록과 그 revision이다(32.15절 b4b-D5 —
    // 하나만 채운다). unregister는 해제가 Busy로 미뤄진 지운 선언이다(token이 그 등록).
    struct RetiredValue {
        UniquePtr<detail::ScriptEnumRecord> enumRecord;
        UniquePtr<detail::ScriptStructRecord> structRecord;
        TypeId id{};
        uint32 revision = 0;
        bool unregister = false;
    };
    Array<RetiredValue> retiredValues_;
    // R2 reload의 값 타입 준비 문맥이다(32.15절 b4b-D3 — 준비 동안만, 등록 본문이 revision 모드로
    // 돈다).
    detail::ScriptValueRevision* valueRevision_ = nullptr;
    // revision 교체를 기다리는 객체다(32.7절 b-D5 5 — Busy·할당 실패).
    struct PendingReplacement {
        ObjectHandle object;
        TypeId type{};
    };
    Array<PendingReplacement> pendingReplacements_;
    Array<UniquePtr<detail::ScriptClassRecord>> classes_;
    // 모듈이 선언한 Sparks enum의 런타임 등록이다(12절 EI2f8e2 — 등록 순, 해제는 클래스 뒤 역순).
    Array<UniquePtr<detail::ScriptEnumRecord>> enums_;
    // 모듈이 선언한 Sparks struct의 런타임 등록이다(12절 EI2f8e3d — 멤버 struct가 먼저, 해제는
    // 클래스 뒤·enum 앞 역순).
    Array<UniquePtr<detail::ScriptStructRecord>> structs_;
    HashMap<uint64, InstanceState> instances_;
    // 모듈 상태를 답하는 쪽이다.
    ScriptModuleStandingSource standing_{};
    // Sparks 클래스 이벤트의 VM 정규 key 이름(`선언클래스.이벤트` — 같은 글자는 하나)이다(13장
    // 17.6절 d2d — PostNative 항목이 전달까지 빌리므로 runtime 수명).
    Array<UniquePtr<String>> eventKeys_;
    // 엔진 쪽 발행의 VM 인자 작업 목록이다(17.7절 — 변환과 PostNative 사이에 재진입이 없어 함께
    // 쓴다, 발행마다 할당하지 않는다).
    Array<uint64> eventScalars_;
    Array<uint64> eventRefs_;
    Array<sparks::VmBuffer*> eventBuffers_;
    // 재정의 호출(InvokeOverride)의 인자 배열이다. 스레드 동기 진입 깊이마다 하나라(44장 d-D6 7행)
    // 재정의 안의 C++ 호출이 다시 재정의로 오는 중첩이 바깥 호출의 배열을 덮지 않고, 호출마다
    // 할당하지 않는다(깊이마다 처음 쓸 때 만든다).
    struct OverrideScratch {
        explicit OverrideScratch(Allocator& allocator) noexcept
            : scalars(allocator), refs(allocator), buffers(allocator) {
        }

        Array<uint64> scalars;
        Array<uint64> refs;
        Array<sparks::VmBuffer*> buffers;
    };

    Array<UniquePtr<OverrideScratch>> overrideScratch_;
    // 바뀐 필드가 있는 instance(VM Ref 값 — attach가 자리를 잡는다), Flush가 꺼낸 묶음, 통지 중인
    // 한 instance의 필드 목록(Flush가 instance 목록과 바꿔 쓴다), Flush 중인지.
    Array<uint64> dirty_;
    Array<uint64> flushing_;
    Array<Guid> notifying_;
    bool flushingWrites_ = false;
    // Flush·바깥 진입 끝의 반복 상한(통지가 쓰기를 계속 낳는 순환 — 남은 것은 다음 Flush로).
    static constexpr uint32 MaxFlushRounds = 64;
    // 수명 통로(14절 EI3b1b): Start가 Wanted·Running인 instance(VM Ref 값 — 1M+ 객체를 훑지
    // 않는다), 관찰자에 알릴 객체, 관찰자, 진입 깊이, 연 단계 키·수.
    Array<uint64> starts_;
    Array<ObjectHandle> startsDone_;
    // 수명 통지 bridge(a1-D6)와 closed를 이미 알렸는지다.
    Array<ScriptRuntimeListener> listeners_;
    bool listenersClosed_ = false;
    void NotifyClosed() noexcept;
    StartObserver startObserver_ = nullptr;
    void* startObserverUser_ = nullptr;
    StartObserver startBeginObserver_ = nullptr;
    void* startBeginObserverUser_ = nullptr;
    TickStateObserver tickStateObserver_ = nullptr;
    void* tickStateObserverUser_ = nullptr;
    RevisionObserver revisionObserver_ = nullptr;
    void* revisionObserverUser_ = nullptr;
    ScriptRegenerationHandler* regenerationHandler_ = nullptr;
    // 마지막 재생성 묶음 결과다(c6c-D1 — LastRegeneration).
    Array<ScriptRegenerationPair> regenerationPairs_;
    Array<ObjectHandle> regenerationEnded_;
    bool regenerationIncomplete_ = false;
    // 마지막 reload가 revision을 바꾼 클래스다(f3-D6 — LastRevisedTypes).
    Array<TypeId> revisedTypes_;
    // 확정한 reload의 수다(ReloadCount).
    uint32 reloadCount_ = 0;
    // 프레임 끝 재시도가 revision을 바꾼 클래스다(rm-D2 — RetriedTypes).
    Array<TypeId> retriedTypes_;
    bool retriedTypesIncomplete_ = false;
    // 재생성 종료 중 새 객체를 붙이지 않을 클래스 기록이다(30장 32.44절 c4c-D1 — End 동안만
    // 걸린다).
    Span<const detail::ScriptClassRecord* const> ending_;
    // 바깥 진입 경계 콜백과, 지금 바깥 진입이 begin을 불렀는지(그 진입의 end 짝 — 경계 콜백과
    // 함께 저장한다).
    EntryBoundary entryBegin_ = nullptr;
    EntryBoundary entryEnd_ = nullptr;
    void* entryContext_ = nullptr;
    EntryBoundary openEntryEnd_ = nullptr;
    void* openEntryContext_ = nullptr;
    uint32 lifecycleDepth_ = 0;
    // 열린 spawn 범위 수와 생성 수(조각 — 조각 끝에 0, 단계 — 단계를 열 때 0)다(29.18절 b-D6).
    uint32 spawnScopes_ = 0;
    // 편집 모드다(SetEditMode — f3-D10).
    ScriptEditMode editMode_ = ScriptEditMode::None;
    uint32 fragmentSpawns_ = 0;
    uint32 stageSpawns_ = 0;
    struct StageKey {
        uint64 frameIndex = 0;
        uint8 phase = 0;
        uint8 hook = 0;
        bool open = false;
    };
    StageKey stage_;
    uint64 stagesOpened_ = 0;
    uint64 pendingHookSkips_ = 0;
    // 엔진 Event 구독 표다(13장 d1-D4 — 따로 할당, 소멸 때 Close가 넘긴다 — 엔진 항목이 남으면
    // 마지막 release가 해제한다). 엔진 Event 연결이 없었으면 null이다.
    detail::ScriptEventLinks* eventLinks_ = nullptr;
    // script trace 기록기다(16장 20.6절 g3 — 채널이 처음 켜진 프레임에 만든다). session보다 앞
    // 멤버라 session이 먼저 소멸한다(관찰이 기록기를 가리킨다).
    UniquePtr<detail::ScriptTraceRecorder> trace_;
    // 채널 상태를 읽어 관찰을 두거나 떼고 카운터를 갱신한다(BeginFrame).
    void UpdateTrace() noexcept;
    bool traceInstalled_ = false;
    bool traceAllocationWarned_ = false;
    // 마지막 멤버라 먼저 소멸한다(모듈·host보다 먼저 — instance가 모듈을 가리킨다).
    sparks::VmSession session_;
};

} // namespace rocks
