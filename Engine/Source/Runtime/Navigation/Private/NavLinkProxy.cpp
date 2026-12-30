// off-mesh link Actor(Docs/Design/Navigation 6.3.2절 NV6a2, Docs/Design/AiRuntime 10.5절 — UE
// ANavLinkProxy).
#include <Navigation/NavLinkProxy.generated.h>
#include <Navigation/NavLinkCustomComponent.generated.h>
#include <Navigation/NavLinkProxy.h>
#include <World/Actor.generated.h>
#include <World/Movement/PathFollowingAgentComponent.generated.h>
#include <World/Movement/PathFollowingAgentComponent.h>
#include <World/World.h>

namespace rocks {

NavLinkProxy::NavLinkProxy(Allocator& allocator) noexcept
    : Actor(allocator), onSmartLinkReached(allocator) {
}

Result<void> NavLinkProxy::InitSubobjectDefaults(SubobjectDefaultsContext& context) noexcept {
    return context.With(&NavLinkProxy::smartLinkComp,
                        [](NavLinkCustomComponent& link) noexcept -> Result<void> {
                            link.SetNavigationRelevancy(false);
                            return Result<void>::Success();
                        });
}

Result<void> NavLinkProxy::OnAwake() noexcept {
    // UE 생성자 SetMoveReachedLink + PostRegisterAllComponents SetNavigationRelevancy(기본 거짓은
    // InitSubobjectDefaults가 등록 전에 둔다 — 참일 때만 바뀐다).
    const bool relevant = smartLinkIsRelevant;
    (void)GetWorld().With<NavLinkCustomComponent>(
        smartLinkComp.Handle(), [this, relevant](NavLinkCustomComponent& link) noexcept {
            link.SetMoveReachedLink(
                NavMoveReachedLinkDelegate::CreateRaw(this, &NavLinkProxy::NotifySmartLinkReached));
            link.SetNavigationRelevancy(relevant);
        });
    return Actor::OnAwake();
}

void NavLinkProxy::NotifySmartLinkReached(NavLinkCustomComponent& link, ObjectHandle pathFollowing,
                                          const Vec3d& destination) noexcept {
    // UE NotifySmartLinkReached: 경로 추종의 움직이는 Actor(Controller면 그 Pawn)를 알린다.
    (void)link;
    World& world = GetWorld();
    auto agent = world.With<PathFollowingAgentComponent>(
        pathFollowing,
        [](PathFollowingAgentComponent& follower) noexcept { return follower.MovingActor(); });
    if (!agent) {
        return;
    }

    ReceiveSmartLinkReached(WeakObjectRef<Actor>(agent.Value()), destination);
    const EventContext context{world.Objects(), world.Access(), Handle()};
    onSmartLinkReached.Broadcast(context, WeakObjectRef<Actor>(agent.Value()), destination);
}

void NavLinkProxy::ResumePathFollowing(ObjectHandle agent) noexcept {
    // UE ResumePathFollowing: 자기 경로 추종, 없으면 Pawn의 Controller
    // 것(Actor::PathFollowingAgent).
    if (agent.IsNull()) {
        return;
    }

    World& world = GetWorld();
    auto follower =
        world.With<Actor>(agent, [](Actor& actor) noexcept { return actor.PathFollowingAgent(); });
    if (!follower || follower.Value().IsNull()) {
        return;
    }

    const ObjectHandle link = smartLinkComp.Handle();
    (void)world.With<PathFollowingAgentComponent>(
        follower.Value(),
        [link](PathFollowingAgentComponent& path) noexcept { path.FinishUsingCustomLink(link); });
}

void NavLinkProxy::ScriptResumePathFollowing(WeakObjectRef<Actor> agent) noexcept {
    ResumePathFollowing(agent.Handle());
}

void NavLinkProxy::ReceiveSmartLinkReached(WeakObjectRef<Actor> agent, Vec3d destination) noexcept {
    static_cast<void>(agent);
    static_cast<void>(destination);
}

bool NavLinkProxy::IsSmartLinkEnabled() const noexcept {
    auto enabled = GetWorld().With<NavLinkCustomComponent>(
        smartLinkComp.Handle(),
        [](NavLinkCustomComponent& link) noexcept { return link.IsEnabled(); });
    return enabled && enabled.Value();
}

void NavLinkProxy::SetSmartLinkEnabled(bool enabled) noexcept {
    (void)GetWorld().With<NavLinkCustomComponent>(
        smartLinkComp.Handle(),
        [enabled](NavLinkCustomComponent& link) noexcept { link.SetEnabled(enabled); });
}

bool NavLinkProxy::HasMovingAgents() const noexcept {
    auto moving = GetWorld().With<NavLinkCustomComponent>(
        smartLinkComp.Handle(),
        [](NavLinkCustomComponent& link) noexcept { return link.HasMovingAgents(); });
    return moving && moving.Value();
}

} // namespace rocks
