#pragma once

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>
#include <Object/EditChange.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRefs.h>
#include <World/ActorPlacement.h>
#include <World/WorldTypes.h>

namespace rocks {

class Actor;
class ActorDuplicateContext;
class ShapeLineList;

// Actor에 속하는 기능 단위의 기반이다. 소유 Actor가 강한 GC 간선으로 소유하고 World가 수명을
// 진행한다.
//
// 사용 예:
//   class Health final : public Component {
//       ROCKS_NATIVE_TYPE(Health, Component, 0x...ull, 0x...ull)
//   public:
//       using Component::Component;   // allocator 생성자(Docs/Design/EngineRuntime 31.3절)
//       int32 value = 100;
//   };
//   RegisterNativeClass<Health>(types);                // World 기본 타입 등록 뒤
//   auto health = world.AddComponent<Health>(actor);   // Actor가 이미 초기화됐으면 즉시 OnAwake
//   if (health) {
//       auto hit = world.With<Health>(health.Value(), [](Health& h) noexcept { h.value -= 10; });
//   }
//
// 리플렉션(Docs/Design/ReflectionFoundations.ko.md 9.1절): WorldOnly 리플렉션 클래스다. 영속
// 필드는 enabled(ReadOnly — 경로·리플렉션 쓰기가 World의 활성 전환 hook을 우회하지 않게, 바꿀 때는
// SetEnabled)와 tickSettings(Tick 설정 — 생성자 값은 클래스 기본값, 시작 때 한 번 등록하므로 시작
// 뒤 변경은 반영하지 않는다)이고, World 포인터·소유 Actor·Tick 등록 handle·수명 기록은
// ROCKS_NATIVE(저장하지 않는 런타임 상태)다. 영속 상태를 더하는 파생은 ROCKS_CLASS(WorldOnly
// 상속)로 리플렉션 헤더에, 영속 상태가 없는 런타임 전용 파생은 위처럼 ROCKS_NATIVE_TYPE으로 둔다(그
// 생성 헤더 <World/Component.generated.h>를 RegisterNativeClass 전에 include한다).
//
// 수명:
// - hook 순서: OnRegister -> OnAwake -> OnEnable -> OnStart(시작 단계, 활성일 때) -> OnTick… ->
//   OnDisable -> OnDestroy -> OnUnregister. OnRegister/OnUnregister는 엔진 내부 등록(렌더·물리
//   backend 연결)용이며 게임플레이 hook보다 먼저/나중에 불린다.
// - 소유 Actor가 Constructed이면 FinishSpawning 때(그 hook 안에서 추가해도) 함께 진행한다. 이미
//   초기화된 Actor에 추가하면 즉시 OnRegister·OnAwake·OnEnable을 부르고 OnStart는 Actor 시작 때
//   또는 다음 프레임 시작에 부른다.
// - 소멸자에서 World·다른 객체·외부 관리자를 호출하지 않는다(OnDestroy/OnUnregister에서 반환).
// - World 장부 밖 객체(그래프 로드 등 World::AddComponent 밖에서 만든 Component — HasWorld()가
//   거짓)는 World에 편입되기 전까지 World API를 쓰지 못한다(Destroy는 InvalidArgument).
//
// 스레드: World의 게임 스레드에서만 접근한다.
ROCKS_CLASS(WorldOnly, ScriptType, HiddenInPicker)
class ROCKS_WORLD_API Component : public Object {
    ROCKS_GENERATED_BODY()

public:
    // allocator는 태그 목록용이다(파생은 받은 allocator를 넘긴다 — 31.3절).
    explicit Component(Allocator& allocator) noexcept
        : componentTags_(allocator)
#if ROCKS_WITH_EDITOR_DATA
          ,
          label_(allocator)
#endif
    {
    }

    virtual ~Component() noexcept = default;

    // 소속 World다. AddComponent가 연결한 뒤에만 유효하다(생성자 안이나 World 장부 밖 객체에서는
    // Fatal — 확인이 필요하면 HasWorld).
    World& GetWorld() const noexcept;

    // AddComponent가 World에 연결했는지다. 생성자 안과 World 장부 밖 객체(그래프 로드 등)는
    // 거짓이다.
    bool HasWorld() const noexcept {
        return world_ != nullptr;
    }

    // 소유 Actor의 handle이다.
    ObjectHandle GetOwner() const noexcept {
        return owner_;
    }

    // Sparks `Owner`다(null 아님 계산 속성 — Docs/Design/ScriptRuntime 53장 b-D2). 스크립트가 도는
    // Component는 늘 소유 Actor가 있다. C++ 코드는 handle을 바로 주는 GetOwner를 쓴다.
    //
    // 사용 예(Sparks):
    //   let start = Owner.Location;
    ROCKS_FUNCTION(Pure, ScriptGetter = "Owner", ScriptNonNull)
    WeakObjectRef<Actor> OwnerActor() const noexcept;

    // 소유 Actor의 상태를 이 프로세스가 정하는지다(Actor::HasAuthority와 같은 답 — Docs/Design/
    // EngineRuntime 44.9절). World 밖이면 참이다.
    //
    // 사용 예(클라이언트는 서버가 보낸 값을 기다린다):
    //   if (HasAuthority()) { SetCharge(charge_ - cost); }
    bool HasAuthority() const noexcept;

    ComponentState GetState() const noexcept;

    // World에 등록되어 있는지다(OnRegister 성공 뒤 ~ 해제 전).
    bool IsRegistered() const noexcept {
        return registered_;
    }

    // 파괴를 요청한 이유다(소유 Actor와 함께 파괴되면 Actor의 이유, 먼저 단독으로 파괴됐으면 그
    // 이유 — OnDestroy가 받는 값과 같다). 파괴를 요청하지 않았으면 Destroyed다. 등록 해제를 받는
    // 쪽이 Level이 내려가는 것(RemovedFromWorld)과 게임이 파괴한 것을 가릴 때 쓴다.
    EndPlayReason GetEndReason() const noexcept {
        return endReason_;
    }

    bool IsEnabled() const noexcept {
        return enabled_;
    }

    // 활성을 바꾼다(Actor::SetEnabled와 같은 규칙 — 스크립트에 노출하고, 스크립트 진입 안이면
    // hook은 스크립트 단계 끝에 적용한다).
    ROCKS_FUNCTION(ScriptCallable, ScriptStageDeferred)
    Result<void> SetEnabled(bool enabled) noexcept;

    // 이 Component를 파괴 대기 상태로 만든다(World::DestroyComponent와 같다). Object::Destroy를
    // 가린다. World 장부 밖 객체는 InvalidArgument다.
    Result<void> Destroy() noexcept;

    // 스크립트의 파괴 요청이다(Actor::RequestDestroy와 같은 규칙 — 스크립트 단계 끝 적용, 반복 호출
    // 안전, 그 밖의 실패는 Warning). 사용 예(Sparks): `Shield.RequestDestroy();`
    ROCKS_FUNCTION(ScriptCallable, ScriptStageDeferred) void RequestDestroy() noexcept;

    const TickSettings& GetTickSettings() const noexcept {
        return tickSettings_;
    }

    Result<void> SetTickEnabled(bool enabled) noexcept;

    // SetTickEnabled로 둔 값이다(UE IsComponentTickEnabled — World 밖에서도 기억한 값).
    bool IsTickEnabled() const noexcept {
        return tickEnabled_;
    }

    // ---- 복제(Docs/Design/GameNetworking 6.35절) ----

    // 클라이언트에 이 Component를 맞출지 정한다(UE UActorComponent::SetIsReplicated). 켜면 켜짐,
    // 보임, 배치가 간다. 복제 필드를 가진 클래스는 켜지 않아도 간다. 소유 Actor가 복제되는 동안에만
    // 뜻이 있다. 서버가 옮기는 mesh나, 서버가 실행 중에 더한 Component에 쓴다.
    //
    // 실행 중에 더한 Component는 켜야 클라이언트에 생기고, 끄면 클라이언트에서 없어진다(UE는
    // 남긴다). 클래스가 만드는 Component는 끄면 지금 모습으로 남고, 그 뒤로는 클라이언트의 것이다.
    //
    // 서버에서 부른다. 서버에서 받은 Actor의 것이면 InvalidArgument이고 경고를 남긴다. 파괴 대기면
    // Destroyed다. World 밖에서는 된다. 변경을 듣는 쪽을 부르다 실패하면 값은 바뀐 채 오류를
    // 돌려준다.
    //
    // 사용 예(포탑이 도는 것을 클라이언트가 본다):
    //   if (HasAuthority()) { (void)turret.SetReplicated(true); }
    Result<void> SetReplicated(bool replicated) noexcept;

    // SetReplicated로 둔 값이다. 복제 필드를 가진 클래스여도 켜지 않았으면 거짓이다.
    bool IsReplicated() const noexcept {
        return replicated_;
    }

    // ---- 태그(Docs/Design/EngineRuntime 31.4절 — UE UActorComponent::ComponentTags) ----

    // tag가 들어 있는지다. None은 늘 거짓이다(UE ComponentHasTag).
    bool HasTag(Name tag) const noexcept;

    // 태그 목록이다(순서·중복 그대로). 바꾸면 무효다.
    Span<const Name> ComponentTags() const noexcept {
        return componentTags_.View();
    }

    // tag를 더한다(이미 있으면 아무것도 하지 않고 성공). tag는 이 객체 Registry의 이름 pool에서
    // 발급한 토큰이어야 한다(엔진 World는 Engine::Names()).
    //
    // 사용 예:
    //   auto enemy = engine.Names().TryIntern("Enemy");
    //   if (enemy) {
    //       (void)value.AddTag(enemy.Value());
    //   }
    //
    // 오류(값 그대로): World 장부 밖 객체 InvalidArgument, 파괴 대기 Destroyed, None·다른 pool·옛
    // 토큰 InvalidArgument, Registry에 이름 pool이 없으면 Unsupported, 할당 실패 OutOfMemory다.
    // 스레드: World의 게임 스레드다.
    Result<void> AddTag(Name tag) noexcept;

    // 같은 tag를 모두 뺀다(없으면 아무것도 하지 않고 성공). 오류: 장부 밖 InvalidArgument, 파괴
    // 대기 Destroyed, None InvalidArgument다.
    Result<void> RemoveTag(Name tag) noexcept;

    // 태그 목록을 통째로 바꾼다(중복은 그대로 둔다). 원소마다 AddTag와 같은 검사를 하고, 하나라도
    // 거부하면 값 그대로다. 오류는 AddTag와 같다.
    Result<void> SetTags(Span<const Name> tags) noexcept;

    // 표시 이름(label)의 byte 상한이다(Actor::MaxLabelBytes와 같다).
    static constexpr usize MaxLabelBytes = 256;
    // 표시 이름 필드의 경로 이름이다(편집기 경로 쓰기·상한 검사가 이 이름으로 필드를 찾는다).
    static constexpr StringView LabelFieldName = "componentLabel";

#if ROCKS_WITH_EDITOR_DATA
    // 편집기 표시 이름이다(Docs/Design/RocksStrata 47장 STD294 — UE Instance Component의 객체
    // 이름 자리). 정체성이 아니고 유일하지 않아도 된다. 비면 편집기가 타입 이름을 보인다. 쿠킹
    // 본문·에디터 데이터 없는 빌드에는 없다.
    StringView Label() const noexcept {
        return label_.View();
    }

    // label을 바꾼다(편집·경로 쓰기는 필드를 바로 쓴다). 오류: MaxLabelBytes를 넘으면
    // InvalidArgument, 파괴 대기 Destroyed, 할당 실패 OutOfMemory(값은 그대로).
    //
    // 사용 예:
    //   (void)lamp.SetLabel("Ceiling Lamp");
    Result<void> SetLabel(StringView label) noexcept;

    // 에디터에서 이 컴포넌트나 소유 Actor를 골랐을 때 더 그릴 선을 넣는다(UE
    // FComponentVisualizer::DrawVisualization). 기본은 아무것도 넣지 않는다. 범위가 눈에 보이지
    // 않는 컴포넌트가 재정의한다. HasEditorSelectionLines가 참이거나 아이콘이 있는 컴포넌트에만,
    // 등록된 채 고른 동안 편집 World에서 프레임마다 불린다. 선은 world 공간이고 값이 모두
    // 유한해야 하며, 눌러서 고를 수 없다. 물체에 가리면 안 되는 선은 ShapeLine::isForeground로
    // 넣는다.
    //
    // 사용 예(SceneComponent의 파생):
    //   void AppendEditorSelectionLines(ShapeLineList& lines) const noexcept override {
    //       lines.AddSphere(WorldLocation(), ShapeAxes{}, radius, Color::Yellow());
    //   }
    virtual void AppendEditorSelectionLines(ShapeLineList& lines) const noexcept;

    // 고르면 AppendEditorSelectionLines의 선을 그리는지다. 기본은 거짓이다. 아이콘이 있는
    // SceneComponent는 거짓이어도 그린다. 값은 타입마다 고정이어야 한다.
    virtual bool HasEditorSelectionLines() const noexcept {
        return false;
    }

    // 이 Component가 방금 복제한 것일 때 등록하기 앞에 한 번 부른다. 규칙은 Actor::OnDuplicated와
    // 같다. Actor를 복제했으면 그 Actor의 Actor::OnDuplicated 다음이다. 한 Actor 안에서 Component만
    // 복제했으면 주인은 사본이 아니므로 context.SourceOf(GetOwner())가 null이다.
    virtual Result<void> OnDuplicated(ActorDuplicateContext& context) noexcept {
        (void)context;
        return Result<void>::Success();
    }
#endif

    virtual Result<void> OnAwake() noexcept {
        return Result<void>::Success();
    }

    virtual void OnEnable() noexcept {
    }

    virtual void OnStart() noexcept {
    }

    virtual void OnTick(const TickContext&) noexcept {
    }

    virtual void OnFixedTick(const TickContext&) noexcept {
    }

    virtual void OnLateTick(const TickContext&) noexcept {
    }

    // 보조 Tick 항목 function(0–3)이 실행될 때 부른다(Docs/Design/EngineRuntime 15.6절 ERD148 —
    // UE 추가 FTickFunction의 ExecuteTick). 생성자에서 DeclareTickFunction으로 선언하고
    // World::RegisterTickFunction으로 등록한 항목만 불린다. 건너뛰는 조건은 OnTick과 같다(Playing·
    // 활성, 소유 Actor도).
    virtual void OnTickFunction(uint8 function, const TickContext& context) noexcept {
        static_cast<void>(function);
        static_cast<void>(context);
    }

    virtual void OnDisable() noexcept {
    }

    // 게임플레이 시작에 필요한 의존이 준비됐는지다(Actor::IsReadyToStart와 같은 뜻 — 17.4절 ERD18,
    // CR4·SE-W2). 소유 Actor는 자신과 켜진 모든 Component가 준비된 프레임에 시작한다. 이미
    // Playing인 Actor에 나중에 추가한 Component는 자기 준비만 기다린다. 기본은 참이다.
    virtual bool IsReadyToStart() const noexcept {
        return true;
    }

    // reason은 정리 이유다(17.2절 — 소유 Actor와 함께 정리되면 Actor의 이유).
    virtual void OnDestroy(EndPlayReason) noexcept {
    }

    // --- 시스템 상태(Docs/Design/EngineRuntime 23.2절 CR1) ---

    // 그 종류의 시스템 상태가 지금 있는지다(등록 직후 만들고 해제 직전 지운다).
    bool HasSystemState(SystemStateKind kind) const noexcept {
        const uint32 index = static_cast<uint32>(kind);
        return index < SystemStateKindCount && (systemStates_ & (1u << index)) != 0;
    }

    // 지금 그 종류를 다시 만드는 중인지다(갱신 지점과 즉시 다시 만들기의 DestroySystemState와
    // CreateSystemState 안에서만 참). DestroySystemState가 이것을 보고 외부 상태를 남겨 두었다가
    // 이어지는 CreateSystemState에서 새 값으로 고칠 수 있다. WantsSystemState가 거짓이면 Create가
    // 불리지 않으므로, 남겨 두는 component는 그 종류를 늘 원해야 한다.
    bool IsRecreatingSystemState(SystemStateKind kind) const noexcept {
        const uint32 index = static_cast<uint32>(kind);
        return index < SystemStateKindCount && (recreatingSystemStates_ & (1u << index)) != 0;
    }

    // 그 종류의 시스템 상태를 다시 만들게 표시했고 아직 만들지 않았는지다(MarkSystemStateDirty).
    // 참이면 외부 상태(렌더 장면, 물리)가 지금 값과 다를 수 있다.
    bool IsSystemStateDirty(SystemStateKind kind) const noexcept {
        const uint32 index = static_cast<uint32>(kind);
        return index < SystemStateKindCount &&
               ((dirtySystemStates_ | flushingSystemStates_) & (1u << index)) != 0;
    }

    // 그 종류의 시스템 상태를 다음 갱신 지점(World Tick의 PreRender 단계 끝, 파괴 정리 전)에
    // 지우고 다시 만들게 표시한다(UE MarkRenderStateDirty). 등록 전·파괴 대기·그 종류가 없으면
    // 아무것도 하지 않고 성공한다. 같은 프레임의 중복 표시는 한 번이다. 오류: 범위 밖 종류
    // InvalidArgument, 할당 실패.
    Result<void> MarkSystemStateDirty(SystemStateKind kind) noexcept;

    // 그 종류의 시스템 상태를 그 자리에서 다시 만든다(UE RecreatePhysicsState·
    // EnsurePhysicsStateCreated — 23.2절). 있으면 지우고, WantsSystemState가 참이면 만든다(없던
    // 것도 만든다). 그 종류의 대기 표시는 지운다. 같은 프레임의 다음 질의가 바뀐 상태를 봐야 하는
    // setter가 부른다.
    //
    // 사용 예:
    //   collisionEnabled_ = enabled;
    //   (void)RecreateSystemStateNow(SystemStateKind::Physics);   // 실패해도 값은 바뀌었다
    //
    // 등록 전·해제 뒤·파괴 대기면 아무것도 하지 않고 성공한다. 오류: 범위 밖 종류 InvalidArgument,
    // 같은 종류의 Create·Destroy 안에서 다시 부르면 Busy, Create 실패는 그 오류(그 종류 없이 두고
    // Warning SystemStateRecreateFailed).
    Result<void> RecreateSystemStateNow(SystemStateKind kind) noexcept;

    // --- 타입 규칙(23.2절 CR5). EditorOnly(CR6)는 클래스 플래그(ROCKS_CLASS(EditorOnly))로만
    // 정한다 — Game·Tryout World의 AddComponent가 Unsupported로 거부하고 쿠킹이
    // 뺀다(LevelPackage 6.2절 LP-W5 — 인스턴스 판정을 두지 않는다) ---

    // 이 타입의 규칙이다(인스턴스 virtual — World가 만든 직후 등록 전에 묻는다). 기본은 규칙 없음.
    virtual ComponentTypeRules TypeRules() const noexcept {
        return {};
    }

    // World가 이 Component에서 적는 범위다(World::TrackComponentTransform).
    ComponentTransformTracking TransformTracking() const noexcept {
        return transformTracking_;
    }

protected:
    // 재생성(script hot reload R3) 뒤 반사 밖 native handle을 새 객체로 옮긴다(Docs/Design/
    // ScriptRuntime/28-EI6-Plan.ko.md 32.63절 c5d-D1·32.65절 c5d2-D1 — 반사 필드는
    // ReplaceReferences가 옮긴다). native handle을 가진 클래스는 재정의해 handle마다
    // RemapRegenerationHandle(handle, remap, user)을 부르고 기반 클래스 것을 부른 뒤 바꾼 수를 더해
    // 돌려준다. 기본은 값만 바꾼다 (hook·통지 없음 — 짝은 일대일). 구독·Tick 간선·물리 joint가 묶인
    // 칸은 그 setter로 새 객체에 다시 건다(새 객체는 아직 Constructed다 — 객체를 만들거나 끝내거나
    // 게임 hook을 부르는 setter는 쓰지 않는다). World::RemapRegeneratedHandles만 소유 스레드에서
    // 부른다(protected). 기본은 없음이다(owner_는 늘 살아 있는 소유 Actor다 — 재생성 Actor의
    // component는 함께 끝난다).
    //
    // 사용 예:
    //   uint32 RemapRegenerationHandles(ActorRegenerationRemap remap, void* user) noexcept override
    //   {
    //       uint32 changed = RemapRegenerationHandle(target_, remap, user);
    //       return changed + Component::RemapRegenerationHandles(remap, user);
    //   }
    virtual uint32 RemapRegenerationHandles(ActorRegenerationRemap remap, void* user) noexcept {
        static_cast<void>(remap);
        static_cast<void>(user);
        return 0;
    }

    // 엔진 내부 등록 hook이다. 실패하면 Component를 붙이지 않는다(OnUnregister 없이 정리).
    virtual Result<void> OnRegister() noexcept {
        return Result<void>::Success();
    }

    // OnStart 바로 앞이다(Docs/Design/EngineRuntime 17.8절 ERD189). 게임 프레임워크 컴포넌트가 이미
    // 일어난 일(플레이어 연결, 게임 시작)을 OnStart 전에 알리는 자리다. 게임 코드는 OnStart를 쓴다.
    // 여기서 끄거나 파괴하거나 준비되지 않은 상태로 만들면 OnStart를 부르지 않는다. 다시 켜지거나
    // 준비되면 시작 전에 또 불린다.
    virtual void OnFrameworkStart() noexcept {
    }

    // OnRegister가 성공한 Component의 정리 hook이다. 다른 객체 접근은 World::With로 한다.
    virtual void OnUnregister() noexcept {
    }

    // 시스템 상태 hook이다(23.2절). WantsSystemState가 참인 종류만 등록 직후(OnRegister 뒤)
    // Render → Physics → Audio → EditorSprite 순으로 CreateSystemState를 부른다. 하나라도 실패하면
    // 만든 것을 역순으로 지우고 OnUnregister를 부른 뒤 등록이 실패한다. 해제(OnUnregister 전)에는
    // 있는 것을 역순으로 DestroySystemState한다. 꺼짐(OnDisable)은 지우지 않는다.
    virtual bool WantsSystemState(SystemStateKind) const noexcept {
        return false;
    }

    virtual Result<void> CreateSystemState(SystemStateKind) noexcept {
        return Result<void>::Success();
    }

    virtual void DestroySystemState(SystemStateKind) noexcept {
    }

    // 시스템 상태 kind를 만들었거나(created) 지웠다는 통지다. World가 상태 bit·등록 표지를 확정한
    // 뒤 부르므로(등록은 모든 종류를 만든 뒤, 즉시·갱신 지점 다시 만들기는 진행 표지를 푼 뒤
    // Destroyed → Created 순) 여기서 다시 만들기·값 변경을 해도 된다(UE OnComponentPhysicsState-
    // Changed가 bPhysicsStateCreated 확정 뒤 나는 것과 같다 — PhysicsModule 7.1.19절). 기본은
    // 아무것도 하지 않는다.
    virtual void OnSystemStateChanged(SystemStateKind, bool) noexcept {
    }

    TickSettings& PrimaryTick() noexcept {
        return tickSettings_;
    }

    // 생성자에서 SetReplicated의 클래스 기본값을 정한다(통지 없이).
    void InitializeReplicated(bool replicated) noexcept {
        replicated_ = replicated;
    }

    // 복제 설정을 이쪽에서 바꿔도 되는지다. 오류는 SetReplicated와 같다.
    Result<void> CheckReplicationChange() noexcept;

    // 복제 설정 setter의 Apply다. 관찰자에게 알린다(ActorNoticeKind::ComponentReplicationChanged).
    void OnReplicationAssigned() noexcept;

    // 배치와 함께 보내는 상태(켜짐, 보임)가 바뀐 뒤 부른다. 추적하면 적는다.
    void NoteStateChanged() noexcept;

    // 보조 Tick 항목 function(0–3)을 쓴다고 선언한다(15.6절 — UE bCanEverTick). 생성자에서
    // 부른다(의존 선언의 판정이 이 값을 본다). 저장하지 않는 코드 값이다. 범위 밖 번호는 계약
    // 위반이다.
    //
    // 사용 예(생성자에서):
    //   DeclareTickFunction(ClothStartTickFunction);
    void DeclareTickFunction(uint8 function) noexcept;

    // 보조 항목을 등록할 자리다(15.6절 — UE RegisterComponentTickFunctions(true) 재정의). 시작
    // 처리가 주 Tick을 등록한 직후 한 번 부른다(Component와 소유 Actor가 Playing). 여기서
    // World::RegisterTickFunction을 부르면 그 프레임의 PrePhysics부터 돈다.
    virtual void OnRegisterTickFunctions() noexcept {
    }

    // SetTickEnabled가 주 Tick 켜짐을 바꾼 뒤 부른다(15.6절 — UE SetComponentTickEnabled 재정의
    // 자리, World 밖 포함, 같은 값이면 부르지 않는다). 보조 항목은 주 Tick 켜짐을 따르지 않으므로
    // 함께 끄려면 여기서 해제한다.
    virtual void OnTickEnabledChanged(bool enabled) noexcept {
        static_cast<void>(enabled);
    }

    // 소유 Actor의 충돌 표지(Actor::SetActorEnableCollision)가 바뀐 뒤 부른다(UE
    // OnActorEnableCollisionChanged — Docs/Design/WorldSettings 3.4.1절). 기본은 아무것도 하지
    // 않는다. overlap은 Actor가 한 번 갱신하므로 재정의가 하지 않는다.
    virtual void OnActorEnableCollisionChanged() noexcept {
    }

    // 미룬 편집 효과(Docs/Design/WorldEditing.ko.md 3.1절 3항)다. DeferEditEffect는 setter Apply가
    // 부른다: World에 붙은 객체이고 비트가 꺼져 있으면 켜고 World 대기열에 넣는다(같은 객체는 한
    // 번만). 실행 중 API가 쥔 효과(HoldEditEffect)면 미루지 않고 false를 돌려준다. Apply가 편집
    // 때만 남길 기록이 있으면 그 값으로 가른다.
    bool DeferEditEffect(EditEffect effect) noexcept;

    // 미룬 편집 효과 중 이 클래스 몫을 지금 한다. 편집과 undo 뒤 World::FlushDeferredEditEffects가
    // 부른다. 파생은 자기 비트를 더하고 기반을 부른다.
    virtual void ApplyEditEffects(uint16 effects) noexcept {
        static_cast<void>(effects);
    }

    // 실행 중 API가 setter 전에 효과를 쥔다. setter 하나의 Apply 한 번에만 쓴다: Apply가 쥔 것을
    // 쓰고 나면 통지 안에서 한 다른 편집은 평소처럼 미뤄진다. setter를 이어 부르면 setter마다
    // 다시 쥔다. setter 뒤에는 ReleaseEditEffect나 TakeEditEffect를 부른다. 예:
    //   HoldEditEffect(EditEffect::Transform);
    //   auto assigned = AssignRelativeTransform(transform);
    //   (void)TakeEditEffect(EditEffect::Transform);
    //   ApplyEditEffects(EditEffectBit(EditEffect::Transform));
    void HoldEditEffect(EditEffect effect) noexcept {
        heldEditEffects_ |= EditEffectBit(effect);
    }

    // 쥔 효과를 쓴다. 쥐고 있었으면 true다. Apply가 효과를 미루지 않고 바로 하는 필드에 쓴다.
    bool ConsumeEditEffectHold(EditEffect effect) noexcept {
        const bool held = (heldEditEffects_ & EditEffectBit(effect)) != 0;
        heldEditEffects_ &= static_cast<uint16>(~EditEffectBit(effect));
        return held;
    }

    // 쥔 것만 놓는다. 편집이 미뤄 둔 효과는 그대로 남는다.
    void ReleaseEditEffect(EditEffect effect) noexcept {
        (void)ConsumeEditEffectHold(effect);
    }

    // 쥔 것을 놓고 미뤄 둔 효과도 가져온다. 부른 쪽이 필드의 지금 값으로 효과 전체를 바로 한다.
    // 미뤄 둔 것이 있었으면 true다.
    bool TakeEditEffect(EditEffect effect) noexcept {
        ReleaseEditEffect(effect);
        const bool pending = (pendingEditEffects_ & EditEffectBit(effect)) != 0;
        pendingEditEffects_ &= static_cast<uint16>(~EditEffectBit(effect));
        return pending;
    }

    // 필드의 생성 setter(ROCKS_SETTER)를 부른다. 바뀌었으면 필드의 Apply와 통지가 따른다. 값을 쓴
    // 뒤 통지가 실패하면 Warning을 남긴다. 예:
    //   ChangeField(&PrimitiveComponent::AssignCastShadow, cast);
    template <typename Owner, typename Param, typename Value>
    void ChangeField(Result<void> (Owner::*assign)(Param) noexcept, const Value& value) noexcept {
        if (auto assigned = (static_cast<Owner*>(this)->*assign)(value); !assigned) {
            WarnFieldNotify(assigned.Error());
        }
    }

    // 효과를 부른 쪽이 바로 하는 setter다. Apply가 effect를 미루지 않게 쥐고 쓴다(편집이
    // 미뤄 둔 효과는 그대로 둔다 — Docs/Design/WorldEditing.ko.md 3.1절 3항).
    template <typename Owner, typename Param, typename Value>
    void ChangeFieldNow(EditEffect effect, Result<void> (Owner::*assign)(Param) noexcept,
                        const Value& value) noexcept {
        HoldEditEffect(effect);
        ChangeField(assign, value);
        ReleaseEditEffect(effect);
    }

#if ROCKS_WITH_EDITOR_DATA
    // 편집 경로의 상태 검사다(Docs/Design/WorldEditing.ko.md 3.1절 5항): 파괴 요청된 Component의
    // 편집을 Destroyed로 거부한다(실행 중 API와 같다). 파생 클래스의 BeforeEdit는 이것을 먼저
    // 부른다.
    Result<void> BeforeEdit(const EditChange& change) noexcept;

    // 편집 hook이다(Docs/Design/EngineRuntime 24.3.10절). 사용자·도구 편집에서만 아래 가상 함수를
    // 부른다. 코드가 값을 옮기는 편집은 이미 맞춘 값을 쓴다. hook을 다시 선언하는 파생은 기반 것을
    // 부른다.
    bool CanEdit(const EditQuery& query) const noexcept;
    Result<void> CollectEditCompanions(EditCompanions& out) const noexcept;
    void AfterEdit(const EditChange& change) noexcept;

    // 아래 셋은 파생이 자기 필드가 아니면 기반을 부른다. field는 최상위 필드 id다.
    // 지금 편집할 수 있는 필드인지다(UE CanEditChange 가운데 EnableIf로 쓸 수 없는 조건).
    virtual bool CanEditField(const EditQuery& query) const noexcept;
    // 그 필드의 편집이 함께 바꾸는 필드를 알린다. undo가 같이 되돌린다.
    virtual Result<void> AddLinkedFields(Guid field, EditCompanions& out) const noexcept;
    // 편집된 값을 범위 안으로 옮기고 함께 바뀌는 필드를 쓴다(UE PostEditChangeProperty).
    virtual Result<void> SettleEditedField(Guid field) noexcept;

    // 이 Component의 레벨을 저장하거나 Tryout으로 복사하기 바로 앞에 부른다(UE PreSave —
    // World::NotifyLevelSaving). 다른 객체에서 계산해 저장하는 값을 여기서 채운다. 자기 필드만
    // 고친다. 오류면 저장이 실패한다.
    virtual Result<void> OnLevelSaving() noexcept {
        return Result<void>::Success();
    }
#endif

    // --- World 상태 저장(Docs/Design/SaveGame.ko.md 7.1절 SV-D39) ---
    // 저장할 값의 주인이 필드가 아니라 실행 중의 상태인 Component가 재정의한다. 파생은 자기 필드가
    // 아니면 기반을 부른다.
    //
    // 사용 예(켰을 때만 저장하는 상태):
    //   bool SavesField(const Guid& field) const noexcept override {
    //       return field == GeneratedType<Meter>::NotifyId<&Meter::saved_>()
    //                  ? isOn_ : Component::SavesField(field);
    //   }
    //   Result<void> OnSavingWorldState() noexcept override { return Fill(saved_); }
    //   void OnWorldStateSaved() noexcept override { saved_.Clear(); }

    // 저장 표시(SaveGame)가 있는 최상위 필드를 지금 저장할지다. 거짓이면 그 필드는 지금 없는 것처럼
    // 다룬다. 저장할 필드가 없는 Component는 담지 않는다.
    virtual bool SavesField(const Guid& field) const noexcept {
        (void)field;
        return true;
    }

    // World 상태를 담으려고 저장 필드를 읽기 바로 앞에 부른다. 저장할 필드가 하나라도 있을 때만
    // 부른다. 자기 저장 필드를 채운다. 게임 코드를 부르지 않는다. 오류면 Error 로그를 남기고 이
    // Component를 담지 않는다.
    virtual Result<void> OnSavingWorldState() noexcept {
        return Result<void>::Success();
    }

    // 저장 필드를 읽은 뒤에 부른다. OnSavingWorldState를 불렀으면 실패했어도 부른다. 채운 것을
    // 비운다.
    virtual void OnWorldStateSaved() noexcept {
    }

    // 등록이 끝나면 World가 자식 Actor를 만들지다(ChildActorComponent만 참이다).
    virtual bool MakesChildActor() const noexcept {
        return false;
    }

    // 값을 쓴 뒤 통지가 실패했음을 남긴다.
    void WarnFieldNotify(ErrorCode error) const noexcept;

private:
    friend class World;

    // enabled·tickSettings setter의 Apply다(활성 전환·Tick 다시 등록을 미룬다).
    void OnEnabledAssigned() noexcept;
    void OnTickSettingsAssigned() noexcept;

    ROCKS_NATIVE() World* world_ = nullptr;
    ROCKS_NATIVE() ObjectHandle owner_;
    // Tick 설정이다(A5c — 생성자 값은 클래스 기본값 레코드에 들어가고, 차이 저장이 기본값과 같은
    // 값을 생략하므로 기본값 변경이 인스턴스에 반영된다. 9.1절). 편집·경로 쓰기는 setter를 지나
    // Tick을 다시 등록한다(Docs/Design/WorldEditing.ko.md 3.2절). 실행 중 API는
    // World::SetTickPhase 등이다.
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnTickSettingsAssigned", Name = "tickSettings", Edit,
                   EditScope = "Archetype", Category = "Component Tick", FlattenStruct)
    TickSettings tickSettings_;
    ROCKS_SETTER(AssignTickSettings, tickSettings_)
    // 원하는 활성 상태다. 편집·경로 쓰기는 setter를 지나 활성 전환을 미룬다(실행 중 API는
    // SetEnabled — 같은 setter를 부르고 바로 전환한다).
    ROCKS_PROPERTY(ReadOnly, Replicated, Notify, Apply = "OnEnabledAssigned", Name = "enabled",
                   ScriptReadOnly, Edit, Category = "Activation",
                   Help = "Whether the component is enabled. A disabled component does not tick.")
    bool enabled_ = true;
    ROCKS_SETTER(AssignEnabled, enabled_)
    // 복제 설정이다(설정 자체는 복제하지 않는다). 실행 중 API는 SetReplicated다.
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnReplicationAssigned", Name = "replicated",
                   ScriptReadOnly, Edit, Category = "Replication",
                   DisplayName = "Component Replicates",
                   Help = "Keeps the component up to date on clients while its actor replicates.")
    bool replicated_ = false;
    ROCKS_SETTER(AssignReplicated, replicated_)
    // 태그다(31.4절 — 바꾸기는 AddTag·RemoveTag·SetTags, 편집·경로 쓰기는 setter).
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "componentTags", Edit, Category = "Tags",
                   Help = "Tags for grouping and finding components.")
    Array<Name> componentTags_;
    ROCKS_SETTER(AssignComponentTags, componentTags_)
#if ROCKS_WITH_EDITOR_DATA
    // 표시 이름이다(EditorOnly 필드 — 쿠킹 본문에 없다). Actor::label_과 같은 규칙이다: 부수 효과가
    // 없어 편집 경로가 바로 쓰고, 상한은 편집기 World 문서 규칙(WorldDocument::CheckEdit)이 건다.
    // 도구 이름은 componentTags처럼 앞말을 붙인다 — 파생 컴포넌트가 `label` 필드를 가질 수 있다.
    ROCKS_PROPERTY(EditorOnly, Edit, Name = "componentLabel", DisplayName = "Label",
                   Category = "Component",
                   Help = "Display name of the component in the editor. It does not have to be "
                          "unique.")
    String label_;
#endif
    // 미룬 편집 효과 비트다(EditEffect — World::FlushDeferredEditEffects가 꺼낸다).
    ROCKS_NATIVE() uint16 pendingEditEffects_ = 0;
    // 실행 중 API가 쥔 효과다(HoldEditEffect).
    ROCKS_NATIVE() uint16 heldEditEffects_ = 0;
    ROCKS_NATIVE() bool tickEnabled_ = true;
    // World가 적는 범위다. 레코드의 사본이다(World::TrackComponentTransform).
    ROCKS_NATIVE()
    ComponentTransformTracking transformTracking_ = ComponentTransformTracking::None;
    // World가 관리하는 수명 기록이다.
    ROCKS_NATIVE() ComponentState state_ = ComponentState::Constructed;
    ROCKS_NATIVE() bool registered_ = false;
    ROCKS_NATIVE() bool awake_ = false;
    ROCKS_NATIVE() bool enabledApplied_ = false;
    ROCKS_NATIVE() bool startQueued_ = false;
    // 외부 instance 수명 통로 표지다(ScriptRuntime 11장 14절 EI3b1a): 통로 Awake가 Done(정리의
    // Destroy 조건), 통로 Enable이 Done(Disable 조건), Start가 Pending이라 Tick을 보류 중, 구조
    // 복원으로 값을 decode했다(Awake의 fresh 거짓), 편집 World 모드의 통로 Construct를 불렀다
    // (한 번만 — World::ConstructExternalComponent).
    ROCKS_NATIVE() bool externalAwake_ = false;
    ROCKS_NATIVE() bool externalEnabled_ = false;
    ROCKS_NATIVE() bool externalStartHeld_ = false;
    ROCKS_NATIVE() bool externalDecoded_ = false;
    ROCKS_NATIVE() bool externalConstructed_ = false;
    // 타입이 선언한 통로 hook 비트의 사본이다(Awake 때 — Tick 실행이 타입을 다시 읽지 않게).
    ROCKS_NATIVE() uint16 externalHooks_ = 0;
    // 통로 Tick 계열을 멈췄다(World::StopExternalTicks — 저장하지 않는다, EI3b2 D5).
    ROCKS_NATIVE() bool externalTicksStopped_ = false;
    // 있는 시스템 상태와 다시 만들 표시다(종류마다 비트).
    ROCKS_NATIVE() uint8 systemStates_ = 0;
    ROCKS_NATIVE() uint8 dirtySystemStates_ = 0;
    // 지금 다시 만드는 중인 종류다(즉시·갱신 지점 모두 — 같은 종류 재진입은 Busy).
    ROCKS_NATIVE() uint8 recreatingSystemStates_ = 0;
    // 갱신 지점이 이 Component에서 아직 처리하지 않은 종류다(즉시 다시 만들기가 지운다).
    ROCKS_NATIVE() uint8 flushingSystemStates_ = 0;
    // World의 갱신 목록에 들어 있다(표시 비트와 따로 — 즉시 다시 만들기가 비트를 지워도 한 번만
    // 들어간다).
    ROCKS_NATIVE() bool systemStateQueued_ = false;
    // 단독 파괴(DestroyComponent)의 정리 이유다(먼저 정한 것을 유지한다).
    ROCKS_NATIVE() EndPlayReason endReason_ = EndPlayReason::Destroyed;
    ROCKS_NATIVE() TickHandle ticks_[detail::TickHookCount];
    // 선언한 보조 Tick 항목 비트다(DeclareTickFunction — 등록 handle은 World 레코드에 있다).
    ROCKS_NATIVE() uint8 declaredTickFunctions_ = 0;
};

} // namespace rocks
