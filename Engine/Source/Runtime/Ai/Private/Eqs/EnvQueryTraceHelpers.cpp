// EQS trace 도우미다(UE FEQSHelpers — Docs/Design/AiRuntime 12.3·12.4절).
#include "EnvQueryTraceHelpers.h"

#include "../AiLog.h"

#include <Ai/Eqs/EnvQueryBuildContext.h>
#include <Base/Compiler.h>
#include <Ai/Eqs/EnvQueryContextData.h>
#include <Ai/Eqs/EnvQueryInstance.h>
#include <Ai/Eqs/Items/EnvQueryItemTypeActorBase.h>
#include <Core/Text/NamePool.h>
#include <Gameplay/Controller.generated.h>
#include <Gameplay/Controller.h>
#include <Gameplay/Pawn.generated.h>
#include <Gameplay/Pawn.h>
#include <Object/ObjectRegistry.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Movement/NavMovementComponent.generated.h>
#include <World/Movement/NavMovementComponent.h>
#include <World/Navigation/NavigationSystem.h>
#include <World/Navigation/NavProjectionWork.h>
#include <World/Physics/WorldCollision.h>
#include <World/World.h>
#include <Collision/CollisionShape.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Rotator.h>

namespace rocks {

void EnvTraceData::SetGeometryOnly() noexcept {
    traceMode = EnvQueryTrace::GeometryByChannel;
#if ROCKS_WITH_EDITOR_DATA
    canTraceOnGeometry = true;
    canTraceOnNavMesh = false;
    canDisableTrace = false;
#endif
}

void EnvTraceData::SetNavmeshOnly() noexcept {
    traceMode = EnvQueryTrace::Navigation;
#if ROCKS_WITH_EDITOR_DATA
    canTraceOnGeometry = false;
    canTraceOnNavMesh = true;
    canDisableTrace = false;
#endif
}

namespace eqs_trace {

namespace {

// 점 목록에서 keep이 거짓인 점을 차례를 지키며 뺀다(UE 뒤에서 앞 RemoveAt·StableRemoveIf).
template <class Keep>
void RemoveEqsPoints(Array<NavLocation>& points, Keep&& keep) noexcept {
    usize write = 0;
    for (usize read = 0; read < points.Size(); ++read) {
        if (keep(read)) {
            points[write] = points[read];
            ++write;
        }
    }

    if (write < points.Size()) {
        (void)points.TryRemoveAt(write, points.Size() - write);
    }
}

// agent의 navmesh가 있으면 그 값, 없으면 빈 값이다(UE GetNavDataForProps null — nav 일을 건너뛴다,
// 12.3절 개정 51).
Optional<NavAgentProperties> EqsUsableNavAgent(NavigationSystem& navigation,
                                               const NavAgentProperties& agent) noexcept {
    if (!navigation.HasNavMesh(agent)) {
        return {};
    }

    return agent;
}

} // namespace

Result<void> EnvTraceRuntime::CopyFrom(const EnvTraceData& data,
                                       EnvQueryBuildContext& context) noexcept {
    if (auto copied = filter.TryCopyFrom(data.navigationFilter); !copied) {
        return copied;
    }

    profile.Clear();
    if (!data.traceProfileName.IsNone()) {
        NamePool* names = context.Assets().Names();
        auto lease = names != nullptr ? names->Acquire(data.traceProfileName)
                                      : Result<NameLease>::Failure(ErrorCode::NotFound);
        if (!lease) {
            Log::Error(LogEqs, "Query [{Query}] node [{Node}] trace profile name can't be read",
                       context.QueryName(), context.NodeName());
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (auto assigned = profile.TryAssign(lease.Value().View()); !assigned) {
            return assigned;
        }
    }

    useFilter = data.useNavigationFilter;
    projectDown = data.projectDown;
    projectUp = data.projectUp;
    extentX = data.extentX;
    extentY = data.extentY;
    extentZ = data.extentZ;
    postProjectionVerticalOffset = data.postProjectionVerticalOffset;
    channel = data.traceChannel;
    shape = data.traceShape;
    mode = data.traceMode;
    traceComplex = data.traceComplex;
    return Result<void>::Success();
}

Optional<NavAgentProperties> EqsNavAgentOf(World& world, ObjectHandle actor) noexcept {
    ObjectHandle pawn = actor;
    if (auto controlled = world.With<Controller>(
            actor, [](Controller& controller) noexcept { return controller.PawnHandle(); })) {
        pawn = controlled.Value();
    }

    auto movement = world.With<Pawn>(
        pawn, [](Pawn& value) noexcept { return value.MovementComponentHandle(); });
    if (!movement || movement.Value().IsNull()) {
        return {};
    }

    auto properties = world.With<NavMovementComponent>(
        movement.Value(),
        [](NavMovementComponent& value) noexcept { return value.NavAgentPropertiesForPaths(); });
    if (!properties) {
        return {};
    }

    return properties.Value();
}

Optional<NavAgentProperties> FindEqsNavAgent(EnvQueryInstance& query,
                                             const Guid& overrideContext) noexcept {
    World& world = query.GetWorld();
    NavigationSystem* navigation = world.GetNavigationSystem();
    if (navigation == nullptr) {
        return {};
    }

    if (overrideContext != Guid{}) {
        EnvQueryContextData data(query.ScratchAllocator());
        const bool prepared = query.PrepareContext(overrideContext, data);
        if (data.navigationData.HasValue()) {
            return EqsUsableNavAgent(*navigation, data.navigationData.Value());
        }

        // 후보 Actor가 nav agent면 그 값이다(UE는 querier를 본다 — 12.9절 차이 2).
        if (prepared && data.valueType != nullptr &&
            data.valueType->IsChildOf(EnvQueryItemTypeActorBase::Get())) {
            const auto& actors = static_cast<const EnvQueryItemTypeActorBase&>(*data.valueType);
            const uint8* raw = data.rawData.Data();
            for (int32 index = 0; index < data.numValues; ++index) {
                if (auto agent = EqsNavAgentOf(world, actors.ItemActor(raw)); agent.HasValue()) {
                    return EqsUsableNavAgent(*navigation, agent.Value());
                }

                raw += actors.ValueSize();
            }
        }
    }

    if (auto agent = EqsNavAgentOf(world, query.owner); agent.HasValue()) {
        return EqsUsableNavAgent(*navigation, agent.Value());
    }

    return EqsUsableNavAgent(*navigation, NavAgentProperties{});
}

void RunNavRaycasts(EnvQueryInstance& query, const NavAgentProperties& agent,
                    const EnvTraceRuntime& trace, const Vec3d& source, Array<NavLocation>& points,
                    EqsTraceMode mode) noexcept {
    NavigationSystem* navigation = query.GetWorld().GetNavigationSystem();
    if (navigation == nullptr || points.IsEmpty()) {
        return;
    }

    Array<uint8> hits(query.ScratchAllocator());
    if (auto reserved = hits.TryReserve(points.Size()); !reserved) {
        query.FailStorage(reserved.Error());
        return;
    }

    for (NavLocation& point : points) {
        // UE BatchRaycast: 시작 다각형이 없거나 막히지 않으면 hit 없음이고 점은 끝점 그대로다.
        const NavRaycastResult ray =
            navigation->Raycast(source, point.location, agent, trace.Filter());
        const bool hit = ray.result == NavQueryResult::Success && ray.hit && !ray.startNotNavigable;
        if (hit) {
            point = NavLocation{ray.hitLocation, ray.hitPoly};
        } else {
            point.polyRef = InvalidNavPolyRef;
        }

        (void)hits.TryPushBack(hit ? 1 : 0);
    }

    if (mode == EqsTraceMode::Discard) {
        RemoveEqsPoints(points, [&hits](usize index) noexcept { return hits[index] != 0; });
    }
}

bool ReportEqsNavQuery(EnvQueryInstance& query, const char* step,
                       const Result<void>& result) noexcept {
    if (result) {
        return true;
    }

    if (result.Error() == ErrorCode::OutOfMemory) {
        query.FailStorage(result.Error());
        return false;
    }

    Log::Warning(LogEqs, "Query [{Query}]: navmesh {Step} failed ({Error})", query.QueryName(),
                 StringView(step), ErrorCodeName(result.Error()));
    return false;
}

bool CheckEqsTraceProfile(EnvQueryInstance& query, const EnvTraceRuntime& trace) noexcept {
    if (trace.mode != EnvQueryTrace::GeometryByProfile ||
        query.GetWorld().CollisionProfiles().FindProfile(trace.profile.View()) != nullptr) {
        return true;
    }

    // UE FBatchTrace는 찾기 실패를 보지 않는다(초기화 안 된 채널 — 12.9절 차이 10).
    Log::Error(LogEqs,
               "Query [{Query}]: trace profile {Profile} is not in the collision profile table",
               query.QueryName(), trace.profile.View());
    return false;
}

bool RunEqsPhysTrace(World& world, const EnvTraceRuntime& trace, const Vec3d& start,
                     const Vec3d& end, Span<const ObjectHandle> ignoredActors,
                     Vec3d& hit) noexcept {
    const QueryFilter filter = trace.mode == EnvQueryTrace::GeometryByProfile
                                   ? QueryFilter::ByProfile(trace.profile.View())
                                   : QueryFilter::ByChannel(trace.channel);
    return RunEqsShapeTrace(world, filter, trace.shape,
                            Vec3d(trace.extentX, trace.extentY, trace.extentZ), trace.traceComplex,
                            start, end, ignoredActors, hit);
}

bool RunEqsShapeTrace(World& world, const QueryFilter& filter, EnvTraceShape shape,
                      const Vec3d& extent, bool traceComplex, const Vec3d& start, const Vec3d& end,
                      Span<const ObjectHandle> ignoredActors, Vec3d& hit) noexcept {
    QueryParams params;
    params.traceComplex = traceComplex;
    params.ignoreActors = ignoredActors;
    HitResult result;
    bool blocked = false;
    switch (shape) {
    case EnvTraceShape::Line:
        blocked = LineTraceFirst(world, start, end, filter, params, result);
        break;
    case EnvTraceShape::Sphere:
        blocked = ShapeTraceFirst(world, start, end, Quatd::Identity(),
                                  CollisionShape::Sphere(extent.x), filter, params, result);
        break;
    case EnvTraceShape::Capsule:
        blocked =
            ShapeTraceFirst(world, start, end, Quatd::Identity(),
                            CollisionShape::Capsule(extent.x, extent.z), filter, params, result);
        break;
    case EnvTraceShape::Box: {
        // UE FQuat((End - Start).Rotation()).
        const Quatd rotation = Rotator<double>::FromDirection(end - start).ToQuaternion();
        blocked = ShapeTraceFirst(world, start, end, rotation,
                                  CollisionShape::Box(Vec3d(extent.x, extent.y, extent.z)), filter,
                                  params, result);
        break;
    }
    }

    hit = result.location;
    return blocked;
}

void RunPhysRaycasts(EnvQueryInstance& query, const EnvTraceRuntime& trace, const Vec3d& source,
                     Array<NavLocation>& points, Span<const ObjectHandle> ignoredActors,
                     EqsTraceMode mode) noexcept {
    if (points.IsEmpty()) {
        return;
    }

    const bool known = CheckEqsTraceProfile(query, trace);
    Array<uint8> hits(query.ScratchAllocator());
    if (auto reserved = hits.TryReserve(points.Size()); !reserved) {
        query.FailStorage(reserved.Error());
        return;
    }

    for (NavLocation& point : points) {
        Vec3d at;
        const bool hit = known && RunEqsPhysTrace(query.GetWorld(), trace, source, point.location,
                                                  ignoredActors, at);
        if (hit) {
            point = NavLocation{at, InvalidNavPolyRef};
        }

        (void)hits.TryPushBack(hit ? 1 : 0);
    }

    if (mode == EqsTraceMode::Discard) {
        RemoveEqsPoints(points, [&hits](usize index) noexcept { return hits[index] != 0; });
    }
}

void RunPhysProjection(EnvQueryInstance& query, const EnvTraceRuntime& trace,
                       Array<NavLocation>& points, EqsTraceMode mode, Array<uint8>* hits) noexcept {
    const bool known = CheckEqsTraceProfile(query, trace);
    Array<uint8> local(query.ScratchAllocator());
    Array<uint8>& marks = hits != nullptr ? *hits : local;
    marks.Clear();
    if (auto reserved = marks.TryReserve(points.Size()); !reserved) {
        query.FailStorage(reserved.Error());
        return;
    }

    const Vec3d up(0.0, 0.0, static_cast<double>(trace.projectUp));
    const Vec3d down(0.0, 0.0, static_cast<double>(trace.projectDown));
    const Vec3d lift(0.0, 0.0, static_cast<double>(trace.postProjectionVerticalOffset));
    for (NavLocation& point : points) {
        Vec3d at;
        const bool hit = known && RunEqsPhysTrace(query.GetWorld(), trace, point.location + up,
                                                  point.location - down, {}, at);
        if (hit) {
            point = NavLocation{at + lift, InvalidNavPolyRef};
        }

        (void)marks.TryPushBack(hit ? 1 : 0);
    }

    if (hits == nullptr && mode == EqsTraceMode::Discard) {
        RemoveEqsPoints(points, [&marks](usize index) noexcept { return marks[index] != 0; });
    }
}

void RunRaycastsOnNavHitOnlyWalls(EnvQueryInstance& query, const NavAgentProperties& agent,
                                  const EnvTraceRuntime& trace, const Vec3d& source,
                                  Array<NavLocation>& points,
                                  Span<const ObjectHandle> ignoredActors,
                                  EqsTraceMode mode) noexcept {
    NavigationSystem* navigation = query.GetWorld().GetNavigationSystem();
    if (navigation == nullptr || points.IsEmpty()) {
        return;
    }

    // nav raycast: 통과한 점은 nav 결과(끝점) 그대로, 막힌 점은 (막힌 자리, 원래 끝점) 후보다.
    Array<NavLocation> passed(query.ScratchAllocator());
    Array<Vec3d> starts(query.ScratchAllocator());
    Array<Vec3d> ends(query.ScratchAllocator());
    for (const NavLocation& point : points) {
        const NavRaycastResult ray =
            navigation->Raycast(source, point.location, agent, trace.Filter());
        const bool hit = ray.result == NavQueryResult::Success && ray.hit && !ray.startNotNavigable;
        Result<void> pushed = Result<void>::Success();
        if (hit) {
            pushed = starts.TryPushBack(ray.hitLocation);
            if (pushed) {
                pushed = ends.TryPushBack(point.location);
            }
        } else {
            pushed = passed.TryPushBack(NavLocation{point.location, InvalidNavPolyRef});
        }

        if (!pushed) {
            query.FailStorage(pushed.Error());
            return;
        }
    }

    points.Clear();
    if (auto appended = points.TryAppend(passed.View()); !appended) {
        query.FailStorage(appended.Error());
        return;
    }

    const bool known = starts.IsEmpty() || CheckEqsTraceProfile(query, trace);
    for (usize index = 0; index < starts.Size(); ++index) {
        // UE DoMultiSourceMultiDestinations2D: trace는 원래 끝점까지, 놓치면 끝점 Z를 시작 Z로.
        Vec3d at;
        const bool hit = known && RunEqsPhysTrace(query.GetWorld(), trace, starts[index],
                                                  ends[index], ignoredActors, at);
        if (!hit && mode == EqsTraceMode::Discard) {
            continue;
        }

        const Vec3d flat(ends[index].x, ends[index].y, starts[index].z);
        if (auto pushed = points.TryPushBack(NavLocation{hit ? at : flat, InvalidNavPolyRef});
            !pushed) {
            query.FailStorage(pushed.Error());
            return;
        }
    }
}

void RunNavProjection(EnvQueryInstance& query, const NavAgentProperties& agent,
                      const EnvTraceRuntime& trace, Array<NavLocation>& points,
                      EqsTraceMode mode) noexcept {
    NavigationSystem* navigation = query.GetWorld().GetNavigationSystem();
    if (navigation == nullptr || points.IsEmpty()) {
        return;
    }

    Array<NavProjectionWork> work(query.ScratchAllocator());
    if (auto reserved = work.TryReserve(points.Size()); !reserved) {
        query.FailStorage(reserved.Error());
        return;
    }

    const Vec3d offset =
        trace.projectDown == trace.projectUp
            ? Vec3d::Zero()
            : Vec3d(0.0, 0.0, static_cast<double>((trace.projectUp - trace.projectDown) / 2.0f));
    for (const NavLocation& point : points) {
        NavProjectionWork item;
        item.point = point.location + offset;
        (void)work.TryPushBack(item);
    }

    const Vec3d extent(trace.extentX, trace.extentX, (trace.projectDown + trace.projectUp) / 2.0f);
    // 질의 실패(잘못된 범위·filter)는 투영하지 않은 것과 같다(원인 Warning).
    (void)ReportEqsNavQuery(
        query, "projection",
        navigation->BatchProjectPoints(Span<NavProjectionWork>(work.Data(), work.Size()), extent,
                                       agent, trace.Filter()));
    const Vec3d lift(0.0, 0.0, static_cast<double>(trace.postProjectionVerticalOffset));
    for (usize index = 0; index < points.Size(); ++index) {
        if (work[index].projected) {
            points[index] =
                NavLocation{work[index].location.location + lift, work[index].location.polyRef};
        }
    }

    if (mode == EqsTraceMode::Discard) {
        RemoveEqsPoints(points, [&work](usize index) noexcept { return work[index].projected; });
    }
}

} // namespace eqs_trace

} // namespace rocks
