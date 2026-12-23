#pragma once

#include <Meta/Annotations.h>
#include <Navigation/NavLinkComponent.h>
#include <Navigation/NavLinkCustomComponent.h>
#include <Object/Event.h>
#include <Object/SubobjectDefaultsContext.h>
#include <World/Actor.h>

namespace rocks {

// off-mesh link를 놓는 Actor다(Docs/Design/Navigation 6.3.2절 — UE ANavLinkProxy). 선언 root가
// NavLinkComponent(UE PointLinks)이고, smart link 컴포넌트 smartLinkComp(Docs/Design/AiRuntime
// 10.5절)가 root에 붙는다. smart link는 smartLinkIsRelevant가 참일 때만 navmesh에 든다(UE
// bSmartLinkIsRelevant). 경로 추종이 smart link에 닿으면 onSmartLinkReached가 오고, 처리기가 이동을
// 마치면 ResumePathFollowing을 부른다. Sparks 클래스는 ReceiveSmartLinkReached를 재정의한다
// (Docs/Design/AiRuntime 14.15절).
//
// 사용 예:
//   auto proxy = world.SpawnActor<NavLinkProxy>(SpawnParams::At(transform));
//   (void)proxy.Value()->onSmartLinkReached.TryAddLambda(
//       [](WeakObjectRef<Actor> agent, Vec3d destination) noexcept { ... /* 뛰어넘기 */ });
//   ...
//   proxy.Value()->ResumePathFollowing(agent);   // 착지 뒤 경로 추종을 잇는다
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(ScriptExtensible)
class ROCKS_NAVIGATION_API NavLinkProxy : public Actor {
    ROCKS_GENERATED_BODY()

public:
    explicit NavLinkProxy(Allocator& allocator) noexcept;

    // smart link 컴포넌트를 관여 없음으로 만든다(smartLinkIsRelevant 기본 거짓 — 등록 전에 정해
    // 관여 바뀜이 navigation에 가지 않는다, UE bSmartLinkIsRelevant). 오류 없음.
    static Result<void> InitSubobjectDefaults(SubobjectDefaultsContext& context) noexcept;

    // 선언 root NavLinkComponent다(SpawnActor부터 있다. 파괴되면 null).
    ObjectHandle LinkComponentHandle() const noexcept {
        return linkComponent.Handle();
    }

    // smart link 컴포넌트다(SpawnActor부터 있다. 파괴되면 null).
    ObjectHandle SmartLinkComponentHandle() const noexcept {
        return smartLinkComp.Handle();
    }

    // agent(경로를 따라 움직이는 Actor — Pawn이면 그 Controller의 경로 추종도 찾는다)의 smart link
    // 사용자 이동을 끝내고 경로 추종을 잇는다(UE ResumePathFollowing — AiRuntime AID62).
    void ResumePathFollowing(ObjectHandle agent) noexcept;

    // smart link가 켜졌는지·켜기·사용자 이동 중 agent가 있는지다(컴포넌트에 넘긴다 — UE 같은 이름).
    // 컴포넌트가 없으면 거짓·무동작이다.
    ROCKS_FUNCTION(ScriptCallable) bool IsSmartLinkEnabled() const noexcept;
    ROCKS_FUNCTION(ScriptCallable) void SetSmartLinkEnabled(bool enabled) noexcept;
    ROCKS_FUNCTION(ScriptCallable) bool HasMovingAgents() const noexcept;

    // ResumePathFollowing의 스크립트 판이다.
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "ResumePathFollowing")
    void ScriptResumePathFollowing(WeakObjectRef<Actor> agent) noexcept;

    // 경로 추종이 smart link에 닿았다(UE ReceiveSmartLinkReached). onSmartLinkReached보다 먼저
    // 불린다. C++ 본문은 비어 있다.
    ROCKS_FUNCTION(ScriptOverridable)
    virtual void ReceiveSmartLinkReached(WeakObjectRef<Actor> agent, Vec3d destination) noexcept;

    // 경로 추종이 smart link에 닿았다(UE OnSmartLinkReached). agent는 움직이는 Actor, destination은
    // link 끝 점(cm)이다.
    ROCKS_PROPERTY(ScriptAssignable, Category = "Smart Link", Params = "agent,destination")
    Event<WeakObjectRef<Actor>, Vec3d> onSmartLinkReached;

protected:
    // smart link 관여를 smartLinkIsRelevant로 두고 처리기를 건다(UE PostRegisterAllComponents·
    // 생성자).
    Result<void> OnAwake() noexcept override;

    ROCKS_PROPERTY(Subobject, Root) ObjectRef<NavLinkComponent> linkComponent;
    ROCKS_PROPERTY(Subobject) ObjectRef<NavLinkCustomComponent> smartLinkComp;
    ROCKS_PROPERTY(Edit, Category = "Smart Link",
                   Help = "Whether the smart link affects the navmesh.")
    bool smartLinkIsRelevant = false;

private:
    // 컴포넌트 처리기다(UE NotifySmartLinkReached).
    void NotifySmartLinkReached(NavLinkCustomComponent& link, ObjectHandle pathFollowing,
                                const Vec3d& destination) noexcept;
};

} // namespace rocks
