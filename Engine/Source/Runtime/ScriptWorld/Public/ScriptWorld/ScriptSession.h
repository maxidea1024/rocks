#pragma once

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/StringBuilder.h>
#include <Core/TypeKey.h>
#include <Object/EditObjects.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <ScriptWorld/ActorPhysicsEvents.h>

namespace rocks {

namespace detail {
class ScriptCVarSupport;
class ScriptWorldRegeneration;
} // namespace detail

class World;

namespace config {
class ConfigContext;
} // namespace config

namespace tags {
class TagDictionary;
} // namespace tags

// World를 끝낼 때 session을 어떻게 하는지다(Docs/Design/ScriptRuntime/16-EI3g.ko.md 20.1절 g1-D4 —
// SL 9.1절 종료 경로). CloseSession은 VM session을 닫고 클래스 등록을 풀고 runtime을 소멸한다
// (Tryout Stop·process 종료). Travel은 runtime·VM session·모듈·클래스 등록을 남기고 다음
// BindWorld가 그 World의 Registry에 다시 묶는다.
enum class ScriptWorldEnd : uint8 {
    CloseSession,
    Travel
};

class ScriptSession;

// ScriptSession::BindRegistry의 링크 문맥이다(Docs/Design/ScriptRuntime/38-EI6f3b.ko.md 32.129절
// b2-D1): 임시 Registry에는 World가 없으므로 링크가 보는 태그 사전·설정 문맥을 여기서 받는다.
// world를 주면 그 World에서 빌린다(묶지 않는다 — 태그 사전·설정 문맥·바깥 subsystem). world가
// 없으면 tags·settings를 그대로 쓴다. 비어 있는 값을 쓰는 리터럴의 모듈은 링크가 거부된다(빈 값으로
// 묶지 않는다). world와 tags·settings를 함께 주면 InvalidArgument다.
//   ScriptRegistryContext context;
//   context.tags = &shellTags;
//   context.settings = editorSettings;
struct ScriptRegistryContext {
    World* world = nullptr;
    const tags::TagDictionary* tags = nullptr;
    config::ConfigContext* settings = nullptr;
};

// ScriptSession reload 적용 결과다(Docs/Design/ScriptRuntime/28-EI6-Plan.ko.md 32.4절 a-D6·a-D8).
struct ScriptSessionReload {
    // None이면 적용했다. 아니면 거부 오류(이전 revision 유지)다.
    ErrorCode error = ErrorCode::None;
    ScriptReloadReport report{};
    // 거부 원인(영어 한 줄 — session이 다음 적용까지 쥔다). 적용했으면 비었다.
    StringView reason;
    // 이 session runtime의 R3 재생성 handle 결과다(32.80절 c6c-D3 — 쌍과 짝 없이 끝난 객체,
    // 성공·종료 뒤 거부 모두). runtime에 닿기 전 거부와 runtime 없는 적용은 비었다. session이
    // 복사해 쥐므로(32.81절 c6c2-D5 — 공유 reload가 runtime 결과를 바꿔도 그대로) span은 다음
    // ApplyPendingReload까지 유효하고 EndWorld·Close가 비운다. 복사 할당이 실패하면 비운 채
    // incomplete다. 공유 사슬의 다른 runtime 몫은 그 runtime의 LastRegeneration에 있다.
    ScriptRegenerationOutcome regeneration{};
    // 이번 적용에서 새 TypeSchema revision을 등록한 Sparks 클래스다(35-EI6f.ko.md 32.102절 f3-D6 —
    // R2 제자리 교체와 R3 재생성 모두). 편집기가 그 형 객체의 Inspector·거래 기록 값을 FieldId로
    // 다시 붙인다. regeneration처럼 session 사본이고(다음 ApplyPendingReload까지, EndWorld·
    // Close가 비운다) 복사 할당이 실패하면 비운 채 regeneration.incomplete다. 거부면 비었다.
    // runtime이 아직 없는 session의 적용(첫 BindWorld가 모듈을 등록한다)도 비었다(32.104절 —
    // 편집기는 레벨을 열 때 Inspector·기록부를 새로 짓는다).
    Span<const TypeId> revisedTypes{};
};

#if ROCKS_WITH_EDITOR_DATA

// 편집 World 변경 묶음이다(Docs/Design/ScriptRuntime/36-EI6f4.ko.md 32.113절 rm-D2 —
// ScriptSession::DrainEditChanges). pairs는 R3 재생성의 (옛 객체 from, 같은 정체의 새 객체
// to)다(코어 ObjectReplacement — ReplaceReferences와 같은 형). ended는 짝 없이 끝난 객체다(의도한
// 버림 포함). revisedTypes는 reload가 새 TypeSchema revision을 등록했거나(R2·R3) 프레임 끝 교체
// 대기 재시도가 객체 revision을 바꾼(NotifyFrameEnd) Sparks 클래스다(중복 없음). incomplete면
// 모으는 중 할당이 실패했거나 drain하기 전에 다음 reload 적용이 앞 묶음을 덮어(32.118절 S1 —
// Error 로그) 빠진 것이 있다(편집기는 기록부를 비우고 선택을 지운다 — 35-EI6f.ko.md 32.102절
// f3-D6 정정). view는 다음
// DrainEditChanges·ApplyPendingReload·EndWorld·Close까지 유효하다.
struct ScriptEditChanges {
    Span<const ObjectReplacement> pairs{};
    Span<const ObjectHandle> ended{};
    Span<const TypeId> revisedTypes{};
    bool incomplete = false;

    bool IsEmpty() const noexcept {
        return pairs.IsEmpty() && ended.IsEmpty() && revisedTypes.IsEmpty() && !incomplete;
    }
};

#endif

// 내장 host 정의 엔진 함수 `World.SpawnActor(type: Class<Actor>, at: Transform): Result<Actor>`의
// schema 함수 ID다(Docs/Design/ScriptRuntime/25-EI4-Plan.ko.md 29.23절 b4-D2 — schema의 World 문맥
// 타입이 이 ID로 선언한다, effects spawn). 값으로 고른 Actor 클래스를 at에 만들고 새 Actor의
// Awake·Enable은 부른 조각 안에서 중첩으로 돈다. 실패(abstract·미등록 클래스, Awake·Enable fault
// 포함)는 `Error.SpawnFailed`와 원인 Warning이다.
inline constexpr Guid ScriptWorldSpawnActorFunctionId{0x53575341ull, 0x5350415701ull};

// 내장 host 정의 엔진 함수 `actor.AddComponent(type: Class<Component>): Result<Component>`의 schema
// 함수 ID다(Docs/Design/ScriptRuntime/25-EI4-Plan.ko.md 29.25절 b5-D3 — schema의 Actor 타입이 이
// ID로 선언한다, effects spawn). 값으로 고른 component 클래스를 수신 Actor에 붙이고 새 component의
// Awake·Enable은 부른 조각 안에서 중첩으로 돈다. 실패(죽음·파괴 대기 Actor, abstract·미등록 클래스,
// 규칙 위반, Awake·Enable fault)는 `Error.SpawnFailed`와 원인 Warning이다.
inline constexpr Guid ScriptWorldAddComponentFunctionId{0x53574143ull, 0x4144444301ull};

// ScriptSession이 runtime을 만들 때 공급자를 넣는 확장이다(Docs/Design/ScriptRuntime/
// 20-EI5c.ko.md 24.5절 c2-D3 — 입력·CVar 등 시스템 bridge가 리터럴 공급자·host 언어 함수·host 값
// 종류를 등록한다). install은 runtime 생성 직후·모듈 등록 전에 불리고, 실패하면 reason(영어 한
// 줄)과 함께 오류를 돌려준다(그 BindWorld가 실패한다). name·context는 session보다 오래 살거나 먼저
// RemoveExtension으로 뺀다.
//
// 사용 예:
//   ScriptSessionExtension input{"ScriptInput", &bridge, &ScriptInputBridge::Install};
//   (void)session.AddExtension(input);           // BindWorld 전에
using ScriptSessionInstall = Result<void> (*)(void* context, ScriptSession& session,
                                              ScriptRuntime& runtime,
                                              StringBuilderBase& reason) noexcept;

// session이 world에 묶인 직후, 그 World의 첫 스크립트 수명 hook보다 먼저 불린다(BindWorld가 성공한
// 뒤 — travel의 다시 묶기도). 스크립트 디버거가 여기서 breakpoint가 정해지기를 기다린다. VM 실행을
// 열지 않는다. 임시 Registry 묶기(BindRegistry)에는 불리지 않는다.
using ScriptSessionBound = void (*)(void* context, ScriptSession& session, World& world) noexcept;

struct ScriptSessionExtension {
    StringView name;
    void* context = nullptr;
    ScriptSessionInstall install = nullptr;
    ScriptSessionBound bound = nullptr; // 없어도 된다
};

// 소유 계층(게임·Tryout session)의 Sparks 묶음이다(Docs/Design/ScriptRuntime/11-EI3-Plan.ko.md 14절
// EI3b1c): 더한 bytecode 모듈 목록과, World 하나에 묶였을 때 그 World Registry의 ScriptRuntime을
// 가진다. World 서비스(ScriptWorldSubsystem)가 바깥 계층 창의 키
// `SubsystemKeyOf<ScriptSession>()`로 이 객체를 찾아 묶는다 — 창은 그 키에 `ScriptSession*`을
// 돌려준다(이 키의 계약).
//
// 소유 순서(계약): session 생성 → World 생성(서비스·창) → World Initialize(묶음) →
// AddModule(언제든, 수명 진입 밖) → … → World::Shutdown → EndWorld(world) → World 소멸 → session
// 소멸. World Initialize가 실패해도(묶음이 남을 수 있다) Shutdown → EndWorld를 밟는다. World를 넘는
// 유지 (travel)는 EI3g다 — 그때까지 session 하나가 World 하나에 묶이고 VM session도 그 World와 같이
// 끝난다.
//
// 사용 예:
//   ScriptSession session(allocator);
//   (void)session.AddModule(bytecode, reason);   // bytecode는 session보다 오래 산다
//   // World desc: subsystems에 ScriptWorldSubsystem::Type(), outerSubsystems 창이 &session을
//   돌려줌 (void)world.Initialize();                    // 서비스가 BindWorld
//   ...
//   (void)world.Shutdown();
//   (void)session.EndWorld(world);
//
// 스레드: 묶인 World의 게임 스레드 전용이다.
class ROCKS_SCRIPTWORLD_API ScriptSession final {
public:
    // share는 TypeRegistry를 함께 쓰는 다른 session과 클래스 등록을 공유하는 객체다(ScriptRuntime
    // 16장 20.3절 — session보다 오래 살아야 한다). null이면 공유하지 않는다(runtime 전용).
    explicit ScriptSession(Allocator& allocator, ScriptTypeShare* share = nullptr) noexcept;
    // 묶인 runtime이 남아 있으면 Fatal이다(종료 순서 위반 — EndWorld를 부르지 않았다).
    ~ScriptSession() noexcept;

    ScriptSession(const ScriptSession&) = delete;
    ScriptSession& operator=(const ScriptSession&) = delete;

    // module(session보다 오래 산다)을 더한다: 묶였으면 바로 runtime에 링크·클래스 등록하고, 아니면
    // 목록에만 넣는다(묶을 때 넣은 순서로 등록한다). 실패하면 목록에 남기지 않는다. 실패: 수명 진입
    // 안(VM 실행 중, 자리 콜백·관찰자·통지 안) WrongContext, 링크·등록 거부는 그 오류와 reason(영어
    // 한 줄 — ScriptRuntime::AddModule·RegisterClasses), 할당 실패 OutOfMemory.
    Result<void> AddModule(const sparks::BytecodeModule& module,
                           StringBuilderBase& reason) noexcept;

    // 서로 import하는 모듈 묶음(순환 묶음 — 각 모듈은 session보다 오래 산다)을 더한다
    // (Docs/Design/ScriptRuntime/34-EI6e.ko.md 32.92절 e-D8): 묶였으면 바로 runtime에 한꺼번에
    // 링크하고 모듈 단위 타입 의존 순으로 등록하며(ScriptRuntime::AddModules·RegisterClasses),
    // 아니면 목록에 묶음으로 넣는다(새 runtime의 BindWorld는 목록 전체를, travel 뒤 묶기는 등록하지
    // 않은 꼬리를 묶음 경계대로 등록한다). 하나짜리는 AddModule과 같다. 실패하면 목록에 남기지
    // 않는다.
    //   const sparks::BytecodeModule* const group[] = {&ai, &combat};
    //   if (!session.AddModules(group, reason)) { /* reason: 원인 */ }
    // 실패: 빈 묶음·null 모듈 InvalidArgument, 수명 진입 안 WrongContext, 링크·등록 거부는 그
    // 오류와 reason(모듈 단위 타입 의존 순환 Unsupported 포함), 할당 실패 OutOfMemory.
    Result<void> AddModules(Span<const sparks::BytecodeModule* const> modules,
                            StringBuilderBase& reason) noexcept;

    // 확장 상한이다. 엔진이 여덟을 쓰고 나머지는 플러그인 bridge와 디버거의 몫이다.
    static constexpr usize MaxSessionExtensions = 32;

    // runtime 확장을 더한다(c2-D3). BindWorld가 runtime을 새로 만들 때 넣은 순서로 install한다
    // (travel의 다시 묶기는 install하지 않는다 — runtime이 등록을 지닌다). 실패(모두 원인 Error
    // 로그): runtime이 이미 있으면 WrongContext(공급자는 모듈 링크 전이어야 한다), 이름이 비거나
    // install이 null이면 InvalidArgument, 같은 이름은 AlreadyExists, 상한은 CapacityExceeded.
    Result<void> AddExtension(const ScriptSessionExtension& extension) noexcept;

    // 이름이 name인 확장을 뺀다. session보다 먼저 끝나는 쪽이 부른다. 이미 만든 runtime에 넣은
    // 것(공급자·listener)은 그대로이므로 넣은 쪽이 따로 뺀다. 없으면 아무 일도 하지 않는다.
    void RemoveExtension(StringView name) noexcept;

    usize ExtensionCount() const noexcept {
        return extensionCount_;
    }

    // 모듈 상태를 답하는 쪽을 둔다(ScriptModuleStanding — 기본은 없음). 지금 runtime과 앞으로 만들
    // runtime이 모두 쓴다.
    void SetModuleStandingSource(const ScriptModuleStandingSource& source) noexcept;

    // world의 Registry로 runtime을 만들고 목록의 모듈을 등록한 뒤 Start 완료 관찰자를
    // World::CompleteExternalStart에 잇는다(World 서비스 Initialize가 부른다). 실패하면 만든 것을
    // 되돌린다. 레벨 편집 World(WorldKind::Editor)면 runtime을 편집 모드로, 아니면 일반 모드로
    // 둔다(ScriptRuntime::SetEditMode — 35장 32.106절, 다시 묶기도 같다). 실패: 이미 묶임
    // InvalidArgument(원인 로그 — 여러 World는 EI3g), 등록 실패는 그 오류와 reason, 할당 실패
    // OutOfMemory.
    Result<void> BindWorld(World& world, StringBuilderBase& reason) noexcept;

    // // 묶음을 푼다: runtime의 VM session을 닫고(남은 instance가 있으면 Error 로그 뒤 hook 없이
    // 뗀다 — World가 끝났으니 버그 신호, EI3b2 D6) 클래스 등록을 풀고 runtime을 소멸한다(SR-D2 종료
    // 순서). 클래스 해제가 Busy로 실패하면 반쯤 닫힌 상태로 남는다: VM은 닫혔고 클래스는 등록된
    // 채라 그 사이 그 Sparks 클래스 객체를 만들면 attach가 실패한다 — 쥔 쪽을 놓은 뒤 다시 부르면
    // 닫기(0)를 지나 해제를 잇는다. World를 넘는 유지(travel — EI3g)는 이 경로를 쓰지
    // 않는다(session을 끝낸다). 소유 계층이 그 World의 Shutdown이 성공한 뒤, World 소멸 전에 부른다
    // — Shutdown은 정리 hook(통로 Disable·Destroy — runtime이 살아 있어야 한다) 뒤 GC
    // 회수(release가 Detach)와 Registry 닫기를 하므로 World 서비스 정리 안에서는 할 수 없다.
    // 실패(모두 원인 로그 — 상태는 그대로라 다시 부를 수 있다): 묶인 World가 아님 InvalidArgument,
    // World가 Destroyed가 아님(Shutdown 전·중간 실패 — Registry가 열려 있다) WrongContext, 등록
    // 해제 Busy.
    //
    // end가 Travel이면(g1-D4) runtime의 ReleaseWorld로 묶음만 풀고(남은 instance는 같은 Error 로그)
    // World 콜백을 푼다. runtime·모듈·클래스 등록·VM session은 남고 다음 BindWorld가 다시 묶는다.
    //   (void)old.Shutdown();
    //   (void)session.EndWorld(old, ScriptWorldEnd::Travel);
    //   old.Reset();                                       // 새 World desc의 창이 같은 session
    //   (void)next->Initialize();                          // 서비스가 BindWorld(다시 묶음)
    Result<void> EndWorld(World& world, ScriptWorldEnd end = ScriptWorldEnd::CloseSession) noexcept;

    // World 없는 임시 Registry(레벨 쿠킹·복제·Tryout 편입 — LevelPackage 3.7절 LP8)에 runtime을
    // 세운다(Docs/Design/ScriptRuntime/38-EI6f3b.ko.md 32.129절 b2-D1): BindWorld와 같이 기다리는
    // reload를 적용하고 runtime을 만들어 내장 지원·확장을 넣고 목록의 모듈을 등록한다. runtime은
    // 언제나 편집 모드다(임시 Registry는 실행하지 않는다). CVar 변경 관찰과 World 콜백은 걸지
    // 않는다. 링크가 보는 태그 사전·설정은 context다.
    //   ScriptRegistryContext context{nullptr, &tags, settings};
    //   if (!session.BindRegistry(temporary, temporary.OwnerAccess(), context, reason)) { ... }
    //   ... 본문 작업 → temporary.Shutdown()
    //   (void)session.ReleaseRegistry(temporary);
    // 실패(원인 로그·reason): World·Registry에 이미 묶임, runtime이 남음(travel 뒤), world와
    // tags·settings를 함께 줌, 공유 객체의 TypeRegistry가 다름, 그 Registry에 다른 runtime이 있음
    // InvalidArgument, 등록 실패는 그 오류, 할당 실패 OutOfMemory. 실패하면 runtime을 남기지 않는다
    // (등록 되돌리기마저 실패하면 Registry에 묶인 채 남고 ReleaseRegistry가 다시 해제한다).
    Result<void> BindRegistry(ObjectRegistry& registry, const ObjectAccessContext& access,
                              const ScriptRegistryContext& context,
                              StringBuilderBase& reason) noexcept;

    // BindRegistry의 묶음을 푼다(registry는 Shutdown 뒤 — 객체 없음): VM session 닫기(붙은
    // instance가 남았으면 Error 로그 뒤 hook 없이 뗀다) → 클래스 해제 → runtime 소멸이다. 실패(원인
    // 로그 — 묶인 채 남아 다시 부를 수 있다): 묶인 Registry가 아님 InvalidArgument, 수명 진입 안
    // WrongContext, 등록 해제 Busy.
    Result<void> ReleaseRegistry(ObjectRegistry& registry) noexcept;

    // BindRegistry로 묶인 Registry다(없으면 nullptr).
    ObjectRegistry* BoundRegistry() const noexcept {
        return registry_;
    }

    // 묶이지 않은 session을 닫는다(g1-D4 — travel 뒤 끝나는 게임 session, process 종료): VM session
    // 닫기 → 클래스 해제 → runtime 소멸. runtime이 없으면 할 일이 없다. 실패(원인 로그 — 상태는
    // 그대로라 다시 부를 수 있다): 묶인 World가 있음 InvalidArgument, 수명 진입 안 WrongContext,
    // 등록 해제 Busy. Registry에 묶여 있어도 InvalidArgument다(먼저 ReleaseRegistry).
    Result<void> Close() noexcept;

    // 묶인 runtime이다(묶이지 않았으면 nullptr).
    ScriptRuntime* Runtime() noexcept {
        return runtime_.Get();
    }

    // 묶인 World다(묶이지 않았으면 nullptr).
    World* BoundWorld() const noexcept {
        return world_;
    }

    // runtime의 가장 바깥 수명 진입이 끝날 때(World 진입 계수를 내리고 World 지연 변경을 적용한
    // 뒤) 부를 일이다(Docs/Design/ScriptRuntime/46-ScriptObjects.ko.md 33.12절 so-D5 —
    // ScriptWorldSubsystem이 스크립트 호출 안에서 미룬 스크립트 객체 파괴를 적용한다). work는 VM이
    // 돌지 않는 자리에서 불리며 수명 통로를 부를 수 있다(그 진입은 새 바깥 진입이고 끝에서 다시 이
    // 일을 부른다 — work가 재진입을 막는다). null이면 뗀다.
    //
    // 사용 예:
    //   session.SetEntryEndWork(&ApplyDeferred, this);
    //   session.SetEntryEndWork(nullptr, nullptr);
    using EntryEndWork = void (*)(void* context) noexcept;
    void SetEntryEndWork(EntryEndWork work, void* context) noexcept {
        entryEndWork_ = work;
        entryEndContext_ = context;
    }

    // 설정(CVar)을 읽는 World다(21-EI5d 25절 d-D3): 묶인 World, 묶는 중이면(링크가 CVar 리터럴을
    // 확인할 때) 그 World, 아니면 nullptr이다. 내장 CVar 지원이 이 World의 Settings·CVarScope를
    // 쓴다.
    // BindRegistry 동안에는 그 context의 world다(32.129절 b2-D1).
    World* SettingsWorld() const noexcept {
        return world_ != nullptr ? world_ : binding_ != nullptr ? binding_ : registryContext_.world;
    }

    // 링크·CVar 지원이 읽는 설정 문맥이다: SettingsWorld의 설정 문맥, World가 없으면 BindRegistry
    // context의 settings다(없으면 nullptr — CVar 리터럴 링크가 거부된다).
    config::ConfigContext* LinkSettings() const noexcept;

    // 같은 모듈 객체를 이미 링크한 linked의 답으로 링크하게 한다(Docs/Design/ScriptRuntime/
    // 54-EI11.ko.md 54.6절). 설정 문맥은 만든 스레드에서만 부를 수 있으므로, 합류 session은 CVar와
    // 설정 struct를 문맥에 다시 묻지 않고 linked가 기록한 번호를 쓴다. 두 session의
    // LinkSettings가 같은 문맥일 때만 쓴다(다르면 자기 문맥에 묻는다). linked는 이 session보다 오래
    // 살고, 이 session이 링크하는 동안 바뀌지 않는다. BindRegistry 앞에 부른다.
    //
    // 사용 예(ScriptProgramHost::OpenJoined):
    //   session_.UseLinkAnswers(parent.session_);
    void UseLinkAnswers(const ScriptSession& linked) noexcept {
        linkAnswers_ = &linked;
    }

    // 클래스 등록 공유 객체다(32.129절 b2-D1 — 합류 session이 쓴다): 생성자에 준 객체, 없으면
    // runtime의 객체, runtime도 없으면 nullptr이다.
    ScriptTypeShare* TypeShare() noexcept {
        return share_ != nullptr ? share_ : runtime_ ? &runtime_->TypeShare() : nullptr;
    }

    // 살아 있는 `on CVars.Changed()` 묶음 수다(구독 instance마다 하나 — 21-EI5d 25.6절 d3-D5, 시험·
    // 진단).
    usize CVarChangedBindingCount() const noexcept;

    // WorldService 객체(type)의 `@cvar` 필드에 묶인 World의 World 범위 CVar 값을 쓰고, 그 뒤 바뀐
    // Sync마다 다시 쓴다(21-EI5d 25.9절 d4-D4 — ScriptWorldSubsystem이 service를 만든 뒤 Awake 전에
    // 부른다). 사슬에 `@cvar` 필드가 없으면 아무 일도 없다. 필드 쓰기 실패는 Error 로그(필드는 앞
    // 값). 오류: 거울 대상 목록 할당 실패.
    Result<void> MirrorCVarFields(ObjectHandle service, TypeId type) noexcept;

    // 더한 모듈 수다.
    usize ModuleCount() const noexcept {
        return modules_.Size();
    }

    // 새 프로그램 modules(모듈 전체 — 지금 없는 경로는 더하고 빠진 경로는 지운다, session보다 오래
    // 산다)로 reload를 요청한다(Docs/Design/ScriptRuntime/28-EI6-Plan.ko.md 32.4절 a-D6·32.26절
    // b6-D6). 요청은 한 칸이고
    // 앞 요청을 덮는다. 묶인 World가 있으면 ScriptWorldSubsystem의 프레임 끝 단계가, 없으면 다음
    // BindWorld가 ApplyPendingReload로 적용한다(첫 묶기는 목록을 바꾼 뒤에 묶고, runtime이 남은
    // 묶기는 묶은 뒤에 적용한다 — 거부된 reload가 World를 막지 않는다 — 그 프레임의 Tick은 옛 본문,
    // 다음 프레임부터 새 본문). 결과는 LastReload와 reload 관찰자로 알린다.
    //   (void)session.RequestReload(program, sparks::VmReloadExecutions::Cancel);
    // 빈 목록은 모든 모듈을 지운다(마지막 외부 모듈 내리기 — Docs/Design/SparksRelease.ko.md
    // 7.4절). 실패: null 모듈 InvalidArgument, 할당 실패 OutOfMemory(앞 요청은 그대로).
    Result<void> RequestReload(Span<const sparks::BytecodeModule* const> modules,
                               sparks::VmReloadExecutions executions) noexcept;

    // runtime이 옛 revision의 bytecode를 아직 쥐는지다(34장 e-D9 S4): runtime이 있고 정지 실행의 옛
    // revision(RetiredModules)·옛 클래스·값 기록(RetiredClassRecords·RetiredValueRecords)·revision
    // 교체 대기(PendingReplacements) 중 하나라도 있으면 참이다. 프로그램 소유자가 옛 세대의 모듈을
    // 놓아도 되는지 본다(현재 목록과 대기 reload 요청의 모듈은 이것과 따로 쥔다).
    //
    //   if (!session.HoldsReplacedBytecode()) { olderPrograms.Clear(); }
    bool HoldsReplacedBytecode() const noexcept;

    // 적용을 기다리는 요청이 있는지다.
    bool ReloadPending() const noexcept {
        return reloadPending_;
    }

    // 기다리는 요청을 적용한다(요청이 없으면 할 일이 없다). 수명 진입·VM 실행 밖에서 부른다 —
    // ScriptWorldSubsystem 프레임 끝·BindWorld가 부른다. runtime이 있으면 ScriptRuntime::
    // ReloadModules로 적용하고(추가 모듈은 묶였으면 runtime이 등록하고, 묶이지 않았으면 목록 끝에
    // 두어 다음 묶기가 등록한다 — 지울 모듈은 runtime이 지운다) 성공하면 모듈 목록을 새
    // 프로그램으로 바꾼다. 새 bytecode 모듈의 `@cvar` 변수는 링크 전에 등록하고 옛 bytecode의
    // 거울은 성공 뒤 뺀다. runtime이 없으면(묶은 적 없음) 목록만 바꾼다(다음 BindWorld가 새
    // bytecode를 등록한다). 적용하든 거부하든 요청은 비운다(같은 거부를 매 프레임 되풀이하지
    // 않는다). 실패는 그 오류이고 LastReload에 원인이 있다(경로 없음·겹침 InvalidArgument, `@cvar`
    // 등록 오류 — 설정 문맥 없음 WrongContext 등, 그 밖은 ReloadModules의 오류).
    Result<void> ApplyPendingReload() noexcept;

    // 마지막 적용의 결과다(적용한 적이 없으면 None·빈 보고).
    const ScriptSessionReload& LastReload() const noexcept {
        return lastReload_;
    }

#if ROCKS_WITH_EDITOR_DATA
    // 지난 drain 뒤 이 session runtime에서 생긴 편집 변경을 한 묶음으로 돌려주고 비운다(32.113절
    // rm-D2): 아직 drain하지 않은 마지막 reload 적용의 재생성 쌍·끝난 객체·revision 바꾼 클래스와,
    // 그 뒤 NotifyFrameEnd 재시도가 revision을 바꾼 클래스(ScriptRuntime::RetriedTypes — 가져가며
    // 비운다)다. 셸 Tick이 NotifyFrameEnd 뒤에 부르고 Strata ObjectRemapInput으로 그대로
    // 넘긴다(형이 같아 복사하지 않는다). 재시도는 R2(제자리)뿐이라 pairs를 더하지 않는다.
    // 편집 World는 reload 적용마다 drain한다 — 앞 묶음을 drain하기 전에 다음 적용이 오면 그 묶음은
    // 버려지고 Error 로그 뒤 다음 drain이 incomplete다(32.118절 S1). Tryout·Game 경로는 부르지
    // 않는다(다음 reload 적용이 조용히 앞 묶음을 비운다). 변경이 없으면 빈 묶음이다.
    //   const ScriptEditChanges changes = session.DrainEditChanges();
    //   const editor::ObjectRemapInput input{changes.pairs, changes.ended, changes.revisedTypes};
    //   if (changes.incomplete) { /* 기록부 RequestReset·선택 비우기 */ }
    ScriptEditChanges DrainEditChanges() noexcept;
#endif

    // reload 적용 결과를 받을 관찰자다(EI6f 편집기 표시 — 적용·거부마다 한 번, ApplyPendingReload
    // 안에서). VM을 부르거나 session을 바꾸지 않아야 한다. null이면 알리지 않는다.
    //   session.SetReloadObserver(
    //       [](void* panel, const ScriptSessionReload& result) noexcept { /* 표시 */ }, &panel);
    using ReloadObserver = void (*)(void* context, const ScriptSessionReload& result) noexcept;
    void SetReloadObserver(ReloadObserver observer, void* context) noexcept {
        reloadObserver_ = observer;
        reloadObserverContext_ = context;
    }

    // hook 종류에 대응하는 엔진 Actor 물리 이벤트의 host 정의 번호다(15-EI3f 19.14절 f3e-D5 —
    // BindWorld가 정의한다, ScriptRuntime::EmitHostEvent에 넘긴다). 묶이지 않았으면 의미가 없다.
    uint32 ActorPhysicsEvent(ScriptPhysicsHook hook) const noexcept {
        return actorEvents_[static_cast<uint32>(hook)];
    }

    // BindWorld가 runtime에 두는 World 관찰자다(user는 묶인 World). ScriptWorldSubsystem이 관찰자를
    // 자기 것으로 바꿔 WorldService handle을 가로채고 그 밖의 handle을 이 함수로 넘긴다(15-EI3f
    // 19.5절 f2b-D4).
    //
    // OnStartCompleted: 보류했던 Start의 완료를 World::CompleteExternalStart로 알린다(거부는 Error
    // 로그 — bridge 버그나 다른 World의 handle).
    static void OnStartCompleted(void* user, ObjectHandle handle) noexcept;
    // OnTickState: Tick 계열 fault·격리 객체(stopped)의 외부 Tick 등록을 빼고(EI3b2 D5), reload가
    // Tick 중지를 푼 객체는 되살린다(28장 32.4절 a-D7). 이미 파괴·회수된 객체는 조용히 넘기고 그
    // 밖의 거부는 Warning 로그다.
    static void OnTickState(void* user, ObjectHandle handle, bool stopped) noexcept;
    // OnRevision: R2 reload가 revision을 바꾼 객체의 외부 통로 상태(hook 비트·`@tick` 기본값·Tick
    // 등록)를 World::ApplyExternalRevision으로 맞춘다(29장 32.9절 b2-D3). 이미 파괴·회수된 객체와
    // Actor·Component가 아닌 객체는 조용히 넘기고 그 밖의 거부는 Warning 로그다.
    static void OnRevision(void* user, ObjectHandle handle,
                           const ExternalTickDefaults& previous) noexcept;

private:
    // 바깥 수명 진입 경계다(World 진입 계수 — EI3b2 D2, 끝에서 SetEntryEndWork의 일 — so-D5).
    // user는 이 session이다.
    static void OnEntryBegin(void* user) noexcept;
    static void OnEntryEnd(void* user) noexcept;
    // PendingDestroy 조회(D4)와 수명 묶음 조회다(user는 묶인 World).
    static bool QueryPendingDestroy(void* user, ObjectHandle object) noexcept;
    static ObjectHandle QueryOwningActor(void* user, ObjectHandle object) noexcept;
    static uint64 QueryRandomSeed(void* user, ObjectHandle object) noexcept;
    static bool QueryStartWait(void* user, ObjectHandle object, ObjectHandle& root) noexcept;
    // Start hook을 부르기 바로 앞을 World::BeginExternalStart로 알린다(user는 묶인 World).
    static void OnStartBegins(void* user, ObjectHandle handle) noexcept;
    // runtime에 묶음 group을 링크하고 클래스를 등록한다(모듈마다 `@cvar` 등록이 먼저다).
    Result<void> RegisterGroup(Span<const sparks::BytecodeModule* const> group,
                               StringBuilderBase& reason) noexcept;
    // 목록에서 [begin, end) 묶음을 뺀다(begin·end는 묶음 경계 — 뒤 묶음 끝 번호를 당긴다).
    void RemoveGroup(usize begin, usize end) noexcept;
    // reload가 목록을 바꾼 뒤 경계를 다시 만든다: 등록한 앞부분은 하나짜리, 꼬리는 한 묶음이다.
    void ResetGroupEnds() noexcept;
    // travel 뒤 남은 runtime을 world에 다시 묶고 아직 등록하지 않은 모듈을 등록한다(g1-D4·D5).
    Result<void> Rebind(World& world, StringBuilderBase& reason) noexcept;
    // 새 runtime을 registry에 세운다(BindWorld·BindRegistry 공용 — 32.129절 b2-D1): 공유 객체 검사,
    // 편집 모드·태그 사전, 내장 CVar·시간·생성 지원, watch가 있으면 CVar 변경 관찰, Actor 이벤트,
    // 확장, 목록 모듈 등록이다. target은 로그의 대상 이름이다. 실패하면 runtime을 남기지 않는다.
    // 등록 실패 뒤 클래스 해제마저 실패하면 runtime을 남기고 stuck이 참이다(호출자가 묶음으로
    // 남긴다).
    Result<void> MakeRuntime(ObjectRegistry& registry, const ObjectAccessContext& access,
                             bool editMode, const tags::TagDictionary* tags, World* watch,
                             StringView target, bool& stuck, StringBuilderBase& reason) noexcept;
    // runtime의 World 콜백(진입 경계·파괴 대기·수명 묶음·Start·Tick 관찰자)을 world로 두거나 푼다.
    void SetWorldCallbacks(World* world) noexcept;
    // 적용 결과를 기록하고 관찰자에 알린다(ScriptSessionReload.cpp). ranRuntime이면 runtime의
    // 재생성 결과를 담는다(c6c-D3).
    Result<void> FinishReload(ErrorCode error, const ScriptReloadReport& report,
                              bool ranRuntime) noexcept;
    // lastReload_.regeneration·revisedTypes와 그 사본을 비운다(EndWorld·Close — c6c2-D5·f3-D6).
    void ClearReloadRegeneration() noexcept;

    Allocator* allocator_;
    ScriptTypeShare* share_ = nullptr;
    Array<const sparks::BytecodeModule*> modules_;
    // 묶음마다 modules_ 끝 번호다(오름차순, 마지막은 modules_.Size() — 32.92절 e-D8). registered_는
    // 늘 묶음 경계다.
    Array<usize> groupEnds_;
    // Actor 물리 이벤트 넷을 runtime에 정의한다(모듈 등록 전 — f3e-D5).
    Result<void> DefineActorEvents() noexcept;

    // 내장 CVar 지원이다(21-EI5d 25절 d-D3 — 처음 BindWorld가 만든다). runtime이 이 객체를 함수
    // 문맥으로 쥐므로 runtime보다 먼저 선언한다(runtime이 먼저 소멸한다).
    UniquePtr<detail::ScriptCVarSupport> cvars_;
    // R3 재생성 처리기다(30장 32.42절 c4b-D5 — 처음 World에 묶을 때 만든다). runtime이 쥐므로
    // runtime보다 먼저 선언한다.
    UniquePtr<detail::ScriptWorldRegeneration> regeneration_;
    UniquePtr<ScriptRuntime> runtime_;
    World* world_ = nullptr;
    // 진입 경계 콜백이 알리는 World다(SetWorldCallbacks가 둔다 — 풀면 nullptr).
    World* entryWorld_ = nullptr;
    friend class detail::ScriptCVarSupport;
    // 링크 답을 빌려 줄 session이다(UseLinkAnswers — 없으면 null).
    const ScriptSession* linkAnswers_ = nullptr;
    // 묶기가 끝났다고 확장에 알린다.
    void NotifyBound(World& world) noexcept;

    // 모듈 상태를 답하는 쪽이다(만드는 runtime마다 넘긴다).
    ScriptModuleStandingSource standing_{};
    // 바깥 진입 끝의 일이다(SetEntryEndWork — so-D5).
    EntryEndWork entryEndWork_ = nullptr;
    void* entryEndContext_ = nullptr;
    // BindWorld가 묶는 동안의 World다(끝나면 nullptr — SettingsWorld).
    World* binding_ = nullptr;
    // BindRegistry로 묶인 Registry와 그 링크 문맥이다(32.129절 b2-D1 — 묶는 동안부터 풀 때까지).
    ObjectRegistry* registry_ = nullptr;
    ScriptRegistryContext registryContext_{};
    // runtime에 등록한 모듈 수다(modules_ 앞부분 — g1-D5: 묶이지 않은 동안 더한 모듈은 다음
    // BindWorld가 등록한다).
    usize registered_ = 0;
    uint32 actorEvents_[actor_physics_events::Count] = {};
    ScriptSessionExtension extensions_[MaxSessionExtensions] = {};
    usize extensionCount_ = 0;
    // reload 요청 한 칸과 마지막 결과다(a-D6).
    Array<const sparks::BytecodeModule*> pendingReload_;
    sparks::VmReloadExecutions pendingExecutions_ = sparks::VmReloadExecutions::Cancel;
    bool reloadPending_ = false;
    ScriptSessionReload lastReload_{};
    StringBuilder<256> reloadReason_;
    // lastReload_.regeneration이 가리키는 session 사본이다(c6c2-D5).
    Array<ScriptRegenerationPair> reloadPairs_;
    Array<ObjectHandle> reloadEnded_;
    // lastReload_.revisedTypes가 가리키는 session 사본이다(f3-D6).
    Array<TypeId> reloadRevised_;
    // 마지막 reload 적용 결과를 아직 DrainEditChanges가 가져가지 않았는지다(rm-D2).
    bool reloadUndrained_ = false;
    // 편집 World에서 drain하지 않은 reload 묶음을 다음 적용이 덮었는지다(32.118절 S1 — 다음 drain이
    // incomplete).
    bool editDropped_ = false;
#if ROCKS_WITH_EDITOR_DATA
    // DrainEditChanges가 돌려준 묶음이다(rm-D2 — 다음 drain·reload 적용·EndWorld·Close까지).
    Array<ObjectReplacement> editPairs_;
    Array<ObjectHandle> editEnded_;
    Array<TypeId> editRevised_;
#endif
    ReloadObserver reloadObserver_ = nullptr;
    void* reloadObserverContext_ = nullptr;
};

} // namespace rocks

ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::ScriptSession, ROCKS_SCRIPTWORLD_API)
