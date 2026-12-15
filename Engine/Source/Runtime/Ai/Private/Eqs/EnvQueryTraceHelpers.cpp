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
#include <World/World.h>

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
    if (world.GetNavigationSystem() == nullptr) {
        return {};
    }

    if (overrideContext != Guid{}) {
        EnvQueryContextData data(query.ScratchAllocator());
        const bool prepared = query.PrepareContext(overrideContext, data);
        if (data.navigationData.HasValue()) {
            return data.navigationData;
        }

        // 후보 Actor가 nav agent면 그 값이다(UE는 querier를 본다 — 12.9절 차이 2).
        if (prepared && data.valueType != nullptr &&
            data.valueType->IsChildOf(EnvQueryItemTypeActorBase::Get())) {
            const auto& actors = static_cast<const EnvQueryItemTypeActorBase&>(*data.valueType);
            const uint8* raw = data.rawData.Data();
            for (int32 index = 0; index < data.numValues; ++index) {
                if (auto agent = EqsNavAgentOf(world, actors.ItemActor(raw)); agent.HasValue()) {
                    return agent;
                }

                raw += actors.ValueSize();
            }
        }
    }

    if (auto agent = EqsNavAgentOf(world, query.owner); agent.HasValue()) {
        return agent;
    }

    return NavAgentProperties{};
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
    // 질의 실패(navmesh 없음·잘못된 filter)는 투영하지 않은 것과 같다(Navigation이 원인을 남긴다).
    (void)navigation->BatchProjectPoints(Span<NavProjectionWork>(work.Data(), work.Size()), extent,
                                         agent, trace.Filter());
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
