// smart link 컴포넌트(Docs/Design/AiRuntime 10.4절, Docs/Design/Navigation 6.11절 — UE
// UNavLinkCustomComponent).
#include <Navigation/NavLinkCustomComponent.generated.h>
#include <Navigation/NavLinkCustomComponent.h>
#include <Navigation/NavLinkSourceComponent.generated.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Navigation/INavLinkCustom.generated.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>

#include "NavigationLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Text/NamePool.h>
#include <ContentHashing/DeriveGuid.h>
#include <Core/Guid.h>
#include <Core/Text/String.h>
#include <Core/Math/Transform.h>
#include <Navigation/NavAreaTable.h>
#include <Navigation/NavigationAllocator.h>
#include <World/Actor.h>
#include <World/Navigation/NavigationSystem.h>
#include <World/Physics/OverlapResult.h>
#include <World/Physics/WorldCollision.h>
#include <World/World.h>
#include <string.h>

namespace rocks {

namespace {

// 객체 이름에서 저장 id를 만드는 DeriveGuid 도메인이다(형식을 바꾸면 버전을 올린다).
constexpr const char* NavLinkAuxiliaryDomain = "Rocks.Navigation.LinkAuxiliary.v1";

} // namespace

NavLinkCustomComponent::NavLinkCustomComponent(Allocator& allocator) noexcept
    : NavLinkSourceComponent(allocator), movingAgents_(allocator) {
    // 알림 간격을 셀 때만 Tick한다(UE timer — Rocks World에는 timer가 없다, AiRuntime 10.11절 4).
    PrimaryTick().tick = true;
}

NavLink NavLinkCustomComponent::MakeLink() const noexcept {
    // UE INavLinkCustomInterface::GetModifier + GetNavigationData(떨어짐 투영 0).
    NavLink link;
    link.left = linkRelativeStart;
    link.right = linkRelativeEnd;
    link.direction = linkDirection;
    link.leftProjectHeight = 0.0;
    link.maxFallDownLength = 0.0;
    link.area = LinkAreaName();
    link.supportedAgents = supportedAgents;
    return link;
}

Result<void> NavLinkCustomComponent::AppendNavigationLinks(Array<NavLink>& out) const noexcept {
    return out.TryPushBack(MakeLink()) ? Result<void>::Success()
                                       : Result<void>::Failure(ErrorCode::OutOfMemory);
}

bool NavLinkCustomComponent::NavigationLinkObstacle(Box<double>& localBox,
                                                    Name& area) const noexcept {
    if (!createBoxObstacle) {
        return false;
    }

    // UE FBox::BuildAABB(ObstacleOffset, ObstacleExtent).
    localBox = Box<double>(obstacleOffset - obstacleExtent, obstacleOffset + obstacleExtent);
    area = AreaOrDefault(obstacleArea, NavAreaNullName);
    return true;
}

void NavLinkCustomComponent::UpdateLinkId(NavLinkId id) noexcept {
    if (id == linkId_) {
        return;
    }

    // 구운 tile은 옛 id라 둘레 tile을 다시 짓는다(UE OnRegister의 AddDirtyArea).
    linkId_ = id;
    NotifyLinksChanged();
}

Name NavLinkCustomComponent::LinkAreaName() const noexcept {
    return linkEnabled ? AreaOrDefault(enabledArea, NavAreaDefaultName)
                       : AreaOrDefault(disabledArea, NavAreaNullName);
}

Name NavLinkCustomComponent::AreaOrDefault(Name area, const char* fallback) const noexcept {
    if (!area.IsNone() || !HasWorld()) {
        return area;
    }

    NamePool* names = GetWorld().Objects().Names();
    if (names == nullptr) {
        return area;
    }

    Result<Name> interned = names->TryIntern(StringView(fallback, strlen(fallback)));
    return interned ? interned.Value() : area;
}

bool NavLinkCustomComponent::OnLinkMoveStarted(ObjectHandle pathFollowing,
                                               const Vec3d& destination) noexcept {
    // UE OnLinkMoveStarted: 목록에 넣고 처리기가 있으면 참.
    if (!movingAgents_.TryPushBack(pathFollowing)) {
        Log::Warning(navigation::LogNavigation,
                     "Navigation link {Id} could not record a moving agent: out of memory",
                     linkId_.value);
    }

    if (!onMoveReachedLink_.IsBound()) {
        return false;
    }

    onMoveReachedLink_.Execute(*this, pathFollowing, destination);
    return true;
}

void NavLinkCustomComponent::OnLinkMoveFinished(ObjectHandle pathFollowing) noexcept {
    // UE MovingAgents.Remove — 같은 agent 모두.
    for (usize i = movingAgents_.Size(); i > 0; --i) {
        if (movingAgents_[i - 1] == pathFollowing) {
            (void)movingAgents_.TryRemoveAt(i - 1);
        }
    }
}

bool NavLinkCustomComponent::HasMovingAgents() const noexcept {
    if (!HasWorld()) {
        return false;
    }

    World& world = GetWorld();
    for (const ObjectHandle agent : movingAgents_) {
        if (world.Resolve<Object>(agent)) {
            return true;
        }
    }

    return false;
}

void NavLinkCustomComponent::SetLinkData(const Vec3d& relativeStart, const Vec3d& relativeEnd,
                                         NavLinkDirection direction) noexcept {
    linkRelativeStart = relativeStart;
    linkRelativeEnd = relativeEnd;
    linkDirection = direction;
    NotifyLinksChanged();
}

void NavLinkCustomComponent::SetEnabledArea(Name area) noexcept {
    enabledArea = area;
    if (linkEnabled && CanEverAffectNavigation() && HasWorld()) {
        if (NavigationSystem* navSystem = GetWorld().GetNavigationSystem()) {
            navSystem->UpdateCustomLink(linkId_);
        }
    }
}

void NavLinkCustomComponent::SetDisabledArea(Name area) noexcept {
    disabledArea = area;
    if (!linkEnabled && CanEverAffectNavigation() && HasWorld()) {
        if (NavigationSystem* navSystem = GetWorld().GetNavigationSystem()) {
            navSystem->UpdateCustomLink(linkId_);
        }
    }
}

void NavLinkCustomComponent::SetSupportedAgents(uint32 agentMask) noexcept {
    supportedAgents = agentMask;
    NotifyLinksChanged();
}

void NavLinkCustomComponent::AddNavigationObstacle(Name area, const Vec3d& extent,
                                                   const Vec3d& offset) noexcept {
    obstacleOffset = offset;
    obstacleExtent = extent;
    obstacleArea = area;
    createBoxObstacle = true;
    NotifyLinksChanged();
}

void NavLinkCustomComponent::ClearNavigationObstacle() noexcept {
    obstacleArea = Name();
    createBoxObstacle = false;
    NotifyLinksChanged();
}

void NavLinkCustomComponent::SetEnabled(bool enabled) noexcept {
    if (linkEnabled == enabled) {
        return;
    }

    // UE SetEnabled: 칠하기 → timer 지우기·알림 → modifier 다시 내기.
    linkEnabled = enabled;
    if (HasWorld()) {
        if (NavigationSystem* navSystem = GetWorld().GetNavigationSystem()) {
            navSystem->UpdateCustomLink(linkId_);
        }

        ClearBroadcastTimer();
        if ((linkEnabled && notifyWhenEnabled) || (!linkEnabled && notifyWhenDisabled)) {
            BroadcastStateChange();
        }
    }

    NotifyLinksChanged();
}

Vec3d NavLinkCustomComponent::StartPoint() const noexcept {
    const Transform toWorld(WorldQuaternion(), WorldLocation(), WorldScale3D());
    return toWorld.TransformPoint(linkRelativeStart);
}

Vec3d NavLinkCustomComponent::EndPoint() const noexcept {
    const Transform toWorld(WorldQuaternion(), WorldLocation(), WorldScale3D());
    return toWorld.TransformPoint(linkRelativeEnd);
}

void NavLinkCustomComponent::SetMoveReachedLink(NavMoveReachedLinkDelegate onReached) noexcept {
    onMoveReachedLink_ = Move(onReached);
}

void NavLinkCustomComponent::SetBroadcastData(double radius, CollisionChannel channel,
                                              double interval) noexcept {
    broadcastRadius = radius;
    broadcastChannel = channel;
    broadcastInterval = interval;
}

void NavLinkCustomComponent::SetBroadcastFilter(NavLinkBroadcastFilterDelegate filter) noexcept {
    onBroadcastFilter_ = Move(filter);
}

Result<void> NavLinkCustomComponent::OnRegister() noexcept {
    if (Result<void> registered = NavLinkSourceComponent::OnRegister(); !registered) {
        return registered;
    }

    (void)SetTickEnabled(false);
    World& world = GetWorld();
    // 저장 id가 없으면 객체 이름으로 결정적으로 정한다(UE 생성자 GenerateUniqueAuxiliaryId(경로
    // 이름) — 저장하지 않은 레벨·prefab template도 실행마다 같다). 이름 없는 실행 중 컴포넌트는
    // 구운 tile이 없으므로 무작위다.
    if (auxiliaryId == Guid{}) {
        String name(NavigationAllocator());
        if (world.Objects().GetName(world.Access(), Handle(), name) && !name.IsEmpty()) {
            const StringView text = name.View();
            const Span<const uint8> parts[] = {
                Span<const uint8>(reinterpret_cast<const uint8*>(text.Data()), text.ByteCount())};
            auxiliaryId = DeriveGuid(StringView(NavLinkAuxiliaryDomain),
                                     Span<const Span<const uint8>>(parts));
        } else {
            Result<Guid> issued = TryNewGuid();
            if (!issued) {
                return Result<void>::Failure(issued.Error());
            }

            auxiliaryId = issued.Value();
        }
    }

    // id는 저장 id와 주인 Actor Entity ID로 정한다(UE OnRegister GenerateUniqueId — 레벨 인스턴스·
    // prefab 배치마다 다르다, AiRuntime AID59).
    linkId_ = NavLinkId::Derive(auxiliaryId, world.GetEntityId(GetOwner()));
    NavigationSystem* navSystem = world.GetNavigationSystem();
    if (navSystem == nullptr) {
        Log::Info(navigation::LogNavigation,
                  "Navigation link {Id} has no navigation system; only its path following hooks "
                  "work",
                  linkId_.value);
        return Result<void>::Success();
    }

    Result<void> added = navSystem->RegisterCustomLink(Handle());
    if (!added) {
        Log::Warning(navigation::LogNavigation,
                     "Navigation link {Id} could not be registered: {Error}", linkId_.value,
                     ErrorCodeName(added.Error()));
        return Result<void>::Success();
    }

    registeredLink_ = true;
    return Result<void>::Success();
}

void NavLinkCustomComponent::OnUnregister() noexcept {
    ClearBroadcastTimer();
    if (registeredLink_) {
        registeredLink_ = false;
        // navigation이 먼저 정리되었으면(Deinitialize) 건너뛴다(ND46).
        if (NavigationSystem* navSystem = GetWorld().GetNavigationSystem()) {
            (void)navSystem->UnregisterCustomLink(Handle());
        }
    }

    NavLinkSourceComponent::OnUnregister();
}

void NavLinkCustomComponent::OnTick(const TickContext& context) noexcept {
    if (broadcastRemaining_ <= 0.0) {
        (void)SetTickEnabled(false);
        return;
    }

    broadcastRemaining_ -= context.deltaSeconds;
    if (broadcastRemaining_ <= 0.0) {
        broadcastRemaining_ = 0.0;
        BroadcastStateChange();
    }
}

bool NavLinkCustomComponent::TryLocalBounds(ComponentBounds& local) const noexcept {
    const NavLink link = MakeLink();
    Box<double> obstacle;
    Name area;
    const bool hasObstacle = NavigationLinkObstacle(obstacle, area);
    LinkLocalBounds(Span<const NavLink>(&link, 1), hasObstacle ? &obstacle : nullptr, local);
    return true;
}

void NavLinkCustomComponent::BroadcastStateChange() noexcept {
    // UE BroadcastStateChange: 모으기 → filter → 간격이면 다시 예약.
    Array<ObjectHandle> agents(NavigationAllocator());
    CollectNearbyAgents(agents);
    if (onBroadcastFilter_.IsBound()) {
        onBroadcastFilter_.Execute(*this, agents);
    }

    if (broadcastInterval > 0.0) {
        broadcastRemaining_ = broadcastInterval;
        (void)SetTickEnabled(true);
    }
}

void NavLinkCustomComponent::ClearBroadcastTimer() noexcept {
    broadcastRemaining_ = 0.0;
    if (IsTickEnabled()) {
        (void)SetTickEnabled(false);
    }
}

void NavLinkCustomComponent::CollectNearbyAgents(Array<ObjectHandle>& out) noexcept {
    // UE CollectNearbyAgents: 반경 구 겹침(주인 Actor 무시) → Actor의 경로 추종.
    const ObjectHandle owner = GetOwner();
    if (broadcastRadius < MinimumBroadcastRadius || owner.IsNull() || !HasWorld()) {
        return;
    }

    World& world = GetWorld();
    const ObjectHandle ignored[] = {owner};
    QueryParams params;
    params.ignoreActors = ignored;
    const QueryFilter filter = QueryFilter::ByChannel(broadcastChannel);
    const CollisionShape sphere = CollisionShape::Sphere(broadcastRadius);
    const Vec3d start = StartPoint();
    const Vec3d end = EndPoint();
    const double split = broadcastRadius * BroadcastSplitRatio;
    Vec3d centers[2] = {start, end};
    usize centerCount = 2;
    if ((start - end).LengthSquared() <= split * split) {
        centers[0] = (start + end) * 0.5;
        centerCount = 1;
    }

    Array<OverlapResult> overlaps(NavigationAllocator());
    for (usize c = 0; c < centerCount; ++c) {
        auto found =
            OverlapAll(world, centers[c], Quatd::Identity(), sphere, filter, params, overlaps);
        if (!found) {
            Log::Warning(navigation::LogNavigation,
                         "Navigation link {Id} broadcast query failed to allocate results",
                         linkId_.value);
            return;
        }

        for (const OverlapResult& overlap : overlaps) {
            auto agent = world.With<Actor>(
                overlap.actor, [](Actor& actor) noexcept { return actor.PathFollowingAgent(); });
            if (agent && !agent.Value().IsNull() && !out.TryPushBack(agent.Value())) {
                Log::Warning(navigation::LogNavigation,
                             "Navigation link {Id} broadcast list ran out of memory",
                             linkId_.value);
                return;
            }
        }
    }
}

uint32 NavLinkCustomComponent::RemapRegenerationHandles(ActorRegenerationRemap remap,
                                                        void* user) noexcept {
    // 이동 중 agent 목록은 값만 바꾼다(Docs/Design/EngineRuntime 41장).
    uint32 changed = 0;
    for (ObjectHandle& agent : movingAgents_) {
        changed += RemapRegenerationHandle(agent, remap, user);
    }

    return changed + NavLinkSourceComponent::RemapRegenerationHandles(remap, user);
}

} // namespace rocks
