// subsystem off-mesh link 표(Docs/Design/Navigation 6.3.2절 NV6a2 — 투영·tile 수집·Warning).
#include "NavLinkTable.h"

#include "NavValidation.h"
#include "NavigationLog.h"

#include <Base/NumericLimits.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Transform.h>
#include <Navigation/NavAreaTable.h>
#include <Navigation/NavGeometry.h>
#include <Navigation/NavLink.generated.h>
#include <Navigation/NavLinkSourceComponent.generated.h>
#include <Navigation/NavLinkSourceComponent.h>
#include <Navigation/NavigationSettings.h>
#include <World/Physics/WorldCollision.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <string.h>

namespace rocks::navigation {

namespace {

// 점을 length만큼 아래로 WorldStatic trace해 맞힌 높이로 내린다(ND27 — complex 형상, ignored의
// Actor 무시). 0이면 그대로다.
Vec3d ProjectLinkPoint(World& world, const Vec3d& point, double length,
                       Span<const ObjectHandle> ignored, NavLinkTable& table) noexcept {
    if (length <= 0.0) {
        return point;
    }

    if (world.GetPhysicsScene() == nullptr) {
        if (!table.sceneWarned) {
            table.sceneWarned = true;
            Log::Warning(LogNavigation,
                         "Navigation links are not projected down: the world has no physics "
                         "scene; link points keep their heights");
        }

        return point;
    }

    QueryParams params;
    params.traceTag = StringView("NavLinkProjection");
    params.traceComplex = true;
    params.ignoreActors = ignored;
    HitResult hit;
    if (!LineTraceFirst(world, point, point - Vec3d(0.0, 0.0, length),
                        QueryFilter::ByChannel(CollisionChannel::WorldStatic), params, hit)) {
        return point;
    }

    return Vec3d(point.x, point.y, hit.location.z);
}

// link 값이 쓸 수 있는지다(유한한 점·투영 길이, 유한한 0 이상 snapRadius).
bool LinkValuesValid(const NavLink& link) noexcept {
    return IsFiniteVector(link.left) && IsFiniteVector(link.right) &&
           math::IsFinite(link.leftProjectHeight) && math::IsFinite(link.maxFallDownLength) &&
           math::IsFinite(link.snapRadius) && link.snapRadius >= 0.0;
}

// 두 double이 bit까지 같은지다(NaN도 같은 값이면 같다 — 잘못된 값 link의 Warning도 한 번).
bool SameLinkBits(double a, double b) noexcept {
    uint64 left = 0;
    uint64 right = 0;
    memcpy(&left, &a, sizeof(left));
    memcpy(&right, &b, sizeof(right));
    return left == right;
}

bool SameLinkPoint(const Vec3d& a, const Vec3d& b) noexcept {
    return SameLinkBits(a.x, b.x) && SameLinkBits(a.y, b.y) && SameLinkBits(a.z, b.z);
}

// 두 link 목록이 값까지 같은지다(다시 투영의 이어받기 판정).
bool SameLinkValues(Span<const NavLink> a, Span<const NavLink> b) noexcept {
    if (a.Size() != b.Size()) {
        return false;
    }

    for (usize i = 0; i < a.Size(); ++i) {
        const NavLink& left = a[i];
        const NavLink& right = b[i];
        if (!SameLinkPoint(left.left, right.left) || !SameLinkPoint(left.right, right.right) ||
            left.direction != right.direction ||
            !SameLinkBits(left.leftProjectHeight, right.leftProjectHeight) ||
            !SameLinkBits(left.maxFallDownLength, right.maxFallDownLength) ||
            !SameLinkBits(left.snapRadius, right.snapRadius) || left.area != right.area ||
            left.supportedAgents != right.supportedAgents) {
            return false;
        }
    }

    return true;
}

// 두 상자가 닿는지다(경계 포함).
bool LinkBoundsTouch(const Box<double>& a, const Box<double>& b) noexcept {
    return a.min.x <= b.max.x && b.min.x <= a.max.x && a.min.y <= b.max.y && b.min.y <= a.max.y &&
           a.min.z <= b.max.z && b.min.z <= a.max.z;
}

// 보고 까닭의 Warning 문구다.
StringView DroppedLinkProblem(NavDroppedLinkReason reason) noexcept {
    switch (reason) {
    case NavDroppedLinkReason::StartOffNavmesh:
        return StringView("its start point is not near the navmesh");
    case NavDroppedLinkReason::SpansTiles:
        return StringView("it spans more than one navmesh tile");
    case NavDroppedLinkReason::NoPolygonAtStart:
        return StringView("no navmesh polygon is within its snap radius at the start point");
    }

    return StringView("it was dropped");
}

// 로컬 상자를 toWorld로 옮긴 꼭짓점 8개의 월드 AABB다(link 표 경계 — dirty 영역).
Box<double> LinkObstacleWorldBounds(const Box<double>& local, const Transform& toWorld) noexcept {
    Box<double> bounds = Box<double>::Empty();
    for (uint32 corner = 0; corner < 8; ++corner) {
        const Vec3d point((corner & 1u) != 0 ? local.max.x : local.min.x,
                          (corner & 2u) != 0 ? local.max.y : local.min.y,
                          (corner & 4u) != 0 ? local.max.z : local.min.z);
        bounds = bounds.ExpandedToInclude(toWorld.TransformPoint(point));
    }

    return bounds;
}

} // namespace

usize LinkEntrySlot(const NavLinkTable& table, ObjectHandle component) noexcept {
    usize low = 0;
    usize high = table.entries.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (ObjectHandleLess(table.entries[middle].component, component)) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return low;
}

NavLinkEntry* FindLinkEntry(NavLinkTable& table, ObjectHandle component) noexcept {
    const usize slot = LinkEntrySlot(table, component);
    if (slot < table.entries.Size() && table.entries[slot].component == component) {
        return &table.entries[slot];
    }

    return nullptr;
}

const NavLinkEntry* FindLinkEntryIn(Span<const NavLinkEntry> entries,
                                    ObjectHandle component) noexcept {
    usize low = 0;
    usize high = entries.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (ObjectHandleLess(entries[middle].component, component)) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return low < entries.Size() && entries[low].component == component ? &entries[low] : nullptr;
}

Result<void> QueueLinkProjection(NavLinkTable& table, ObjectHandle component,
                                 const NavNoticeOrigin& origin) noexcept {
    for (NavPendingLink& pending : table.pending) {
        if (pending.component == component) {
            pending.origin = MergeNoticeOrigins(pending.origin, origin);
            return Result<void>::Success();
        }
    }

    if (!table.pending.TryPushBack(NavPendingLink{component, origin})) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<void>::Success();
}

Result<void> ProjectLinkComponent(World& world, const NavAreaTable& areas, double boundsHeight,
                                  const NavLinkSourceComponent& component,
                                  Span<const ObjectHandle> ignoredActors,
                                  const NavLinkEntry* previous, NavLinkTable& table,
                                  NavLinkEntry& out) noexcept {
    const ObjectHandle self = component.Handle();
    out.component = self;
    out.source.Clear();
    out.links.Clear();
    out.warnedAgents.Clear();
    out.warnedValues.Clear();
    out.bounds = Box<double>::Empty();
    out.hasObstacle = false;
    if (Result<void> collected = component.AppendNavigationLinks(out.source); !collected) {
        return collected;
    }

    const Span<const NavLink> links = out.source.View();
    if (!out.links.TryReserve(links.Size()) || !out.warnedAgents.TryResize(links.Size()) ||
        !out.warnedValues.TryResize(links.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    // 값이 같으면 번호·표지를 이어받는다(이동·전체 다시 짓기가 Warning을 되풀이하지 않는다).
    // 번호는 link 자리마다 하나다(뺀 link도 자리를 쓴다 — Warning의 link 번호가 컴포넌트 배열
    // 번호).
    const bool inherited = previous != nullptr && previous->component == self &&
                           previous->warnedAgents.Size() == links.Size() &&
                           previous->warnedValues.Size() == links.Size() &&
                           SameLinkValues(previous->source.View(), links);
    if (inherited) {
        out.firstOwner = previous->firstOwner;
        out.areaWarned = previous->areaWarned;
        for (usize i = 0; i < links.Size(); ++i) {
            out.warnedAgents[i] = previous->warnedAgents[i];
            out.warnedValues[i] = previous->warnedValues[i];
        }
    } else {
        if (table.nextOwner == 0 || table.nextOwner > NumericLimits<uint32>::Max() - links.Size()) {
            table.nextOwner = 1;
        }

        out.firstOwner = table.nextOwner;
        out.areaWarned = false;
        table.nextOwner += static_cast<uint32>(links.Size());
    }

    const Transform toWorld(component.WorldQuaternion(), component.WorldLocation(),
                            component.WorldScale3D());
    const ObjectHandle ownerActor = component.GetOwner();
    Array<ObjectHandle> ignored(NavigationAllocator());
    if (!ignored.TryAppend(ignoredActors) ||
        (!ownerActor.IsNull() && !ignored.TryPushBack(ownerActor))) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize i = 0; i < links.Size(); ++i) {
        const NavLink& link = links[i];
        if (!LinkValuesValid(link)) {
            if (out.warnedValues[i] == 0) {
                out.warnedValues[i] = 1;
                Log::Warning(LogNavigation,
                             "Navigation link {Link} of component #{Slot} has a non-finite point "
                             "or length, or a negative snap radius; it is not built",
                             i, self.slot);
            }

            continue;
        }

        // 방향 이름 뜻대로 시작·끝을 정한다(차이 39). 끝점은 maxFallDownLength, 시작점은
        // leftProjectHeight만큼 내린다(UE는 교환 뒤 Right·Left — 같은 짝이다).
        const bool reversed = link.direction == NavLinkDirection::RightToLeft;
        const Vec3d start = toWorld.TransformPoint(reversed ? link.right : link.left);
        const Vec3d end = toWorld.TransformPoint(reversed ? link.left : link.right);
        NavOffMeshLink projected;
        projected.start =
            ProjectLinkPoint(world, start, link.leftProjectHeight, ignored.View(), table);
        projected.end = ProjectLinkPoint(world, end, link.maxFallDownLength, ignored.View(), table);
        projected.radius = link.snapRadius;
        projected.bidirectional = link.direction == NavLinkDirection::BothWays;
        projected.agentMask = link.supportedAgents;
        projected.owner = out.firstOwner + static_cast<uint32>(i);
        projected.userId = component.NavigationLinkUserId();
        if (!IsFiniteVector(projected.start) || !IsFiniteVector(projected.end)) {
            if (out.warnedValues[i] == 0) {
                out.warnedValues[i] = 1;
                Log::Warning(LogNavigation,
                             "Navigation link {Link} of component #{Slot} is not finite in world "
                             "space; it is not built",
                             i, self.slot);
            }

            continue;
        }

        if (!link.area.IsNone()) {
            const int area = areas.Find(link.area);
            if (area >= 0) {
                projected.area = static_cast<uint8>(area);
            } else if (!out.areaWarned) {
                out.areaWarned = true;
                Log::Warning(LogNavigation,
                             "Navigation link component #{Slot} names an area that is not in the "
                             "navigation area table; its links use the Default area",
                             self.slot);
            }
        }

        const Vec3d grow(link.snapRadius, link.snapRadius, boundsHeight);
        out.bounds = out.bounds.Union(Box<double>::Empty()
                                          .ExpandedToInclude(projected.start)
                                          .ExpandedToInclude(projected.end)
                                          .ExpandedBy(grow));
        // 용량을 잡았으므로 실패하지 않는다.
        (void)out.links.TryPushBack(projected);
    }

    // 상자 obstacle(UE FAreaNavModifier(box, LocalToWorld)) — 모르는 area는 link와 같은 Warning
    // 뒤 내지 않는다(Null 상자를 기본 area로 바꾸면 막으려던 곳이 열린다).
    Box<double> obstacleBox = Box<double>::Empty();
    Name obstacleAreaName;
    if (component.NavigationLinkObstacle(obstacleBox, obstacleAreaName)) {
        const int area = areas.Find(obstacleAreaName);
        if (area < 0) {
            if (!out.areaWarned) {
                out.areaWarned = true;
                Log::Warning(LogNavigation,
                             "Navigation link component #{Slot} names an obstacle area that is not "
                             "in the navigation area table; the obstacle is not built",
                             self.slot);
            }
        } else {
            out.hasObstacle = true;
            out.obstacleBox = obstacleBox;
            out.obstacleToWorld = toWorld;
            out.obstacleArea = static_cast<uint8>(area);
            const Vec3d grow(0.0, 0.0, boundsHeight);
            out.bounds =
                out.bounds.Union(LinkObstacleWorldBounds(obstacleBox, toWorld).ExpandedBy(grow));
        }
    }

    return Result<void>::Success();
}

bool SameProjectedLinks(const NavLinkEntry& a, const NavLinkEntry& b) noexcept {
    if (a.links.Size() != b.links.Size()) {
        return false;
    }

    for (usize i = 0; i < a.links.Size(); ++i) {
        if (!SameLinkPoint(a.links[i].start, b.links[i].start) ||
            !SameLinkPoint(a.links[i].end, b.links[i].end)) {
            return false;
        }
    }

    return true;
}

Result<void> AppendTableLinks(const NavLinkTable& table, const Box<double>* range,
                              const NavLinkOverrides* overrides, NavGeometry& geometry) noexcept {
    for (const NavLinkEntry& stored : table.entries) {
        if (overrides != nullptr && overrides->excluded.Contains(stored.component)) {
            continue;
        }

        const NavLinkEntry* replaced =
            overrides != nullptr ? FindLinkEntryIn(overrides->replaced, stored.component) : nullptr;
        const NavLinkEntry& entry = replaced != nullptr ? *replaced : stored;
        if ((entry.links.IsEmpty() && !entry.hasObstacle) ||
            (range != nullptr && !LinkBoundsTouch(entry.bounds, *range))) {
            continue;
        }

        for (const NavOffMeshLink& link : entry.links) {
            if (Result<void> added = geometry.AddLink(link); !added) {
                return added;
            }
        }

        if (entry.hasObstacle) {
            if (Result<void> added = geometry.AddBoxModifier(
                    entry.obstacleBox, entry.obstacleToWorld, entry.obstacleArea);
                !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

void WarnDroppedLinks(NavLinkTable& table, usize agent,
                      Span<const NavDroppedLink> dropped) noexcept {
    const uint32 agentBit = agent < NavMaxSupportedAgents ? (1u << agent) : 0u;
    for (const NavDroppedLink& report : dropped) {
        for (NavLinkEntry& entry : table.entries) {
            if (report.owner < entry.firstOwner) {
                continue;
            }

            // 컴포넌트 links 배열 번호다(뺀 link도 번호 자리를 쓴다).
            const uint32 number = report.owner - entry.firstOwner;
            if (number >= entry.warnedAgents.Size() ||
                (entry.warnedAgents[number] & agentBit) != 0) {
                continue;
            }

            entry.warnedAgents[number] |= agentBit;
            Log::Warning(LogNavigation,
                         "Navigation link {Link} of component #{Slot} is not usable for supported "
                         "agent {Agent}: {Problem} (tile ({X}, {Y}))",
                         number, entry.component.slot, agent, DroppedLinkProblem(report.reason),
                         report.tile.x, report.tile.y);
        }
    }
}

} // namespace rocks::navigation
