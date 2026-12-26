// navmesh 시험 노드다(UE UEnvQueryTest_Project·_Pathfinding·_PathfindingBatch —
// Docs/Design/AiRuntime 12.6절).
#include "EnvQueryDescription.h"
#include "EnvQueryTraceHelpers.h"

#include <Ai/AiTypes.h>
#include <Ai/Eqs/Contexts/EnvQueryContextQuerier.generated.h>
#include <Ai/Eqs/Contexts/EnvQueryContextQuerier.h>
#include <Ai/Eqs/EnvQueryBuildContext.h>
#include <Base/Compiler.h>
#include <Ai/Eqs/EnvQueryInstance.h>
#include <Ai/Eqs/EnvQueryItemIterator.h>
#include <Ai/Eqs/EnvQueryTestPathfinding.generated.h>
#include <Ai/Eqs/EnvQueryTestPathfinding.h>
#include <Ai/Eqs/EnvQueryTestPathfindingBatch.generated.h>
#include <Ai/Eqs/EnvQueryTestPathfindingBatch.h>
#include <Ai/Eqs/EnvQueryTestProject.generated.h>
#include <Ai/Eqs/EnvQueryTestProject.h>
#include <Ai/Eqs/Items/EnvQueryItemTypePoint.h>
#include <Ai/Eqs/Items/EnvQueryItemTypeVectorBase.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Meta/GeneratedType.h>
#include <World/Navigation/NavPathQuery.h>
#include <World/Navigation/NavPathingDistanceResult.h>
#include <World/Navigation/NavProjectionWork.h>
#include <World/Navigation/NavigationSystem.h>
#include <World/World.h>

namespace rocks {

namespace {

// Pathfinding 수 시험 경계 기본값이다(UE 1000).
constexpr float EqsPathfindingDefaultThreshold = 1000.0f;
// PathfindingBatch 검색 배율 기본값이다(UE 1.5).
constexpr float EqsPathfindingBatchMultiplier = 1.5f;
// 경로 거리 검색의 가장 작은 거리(cm)다(PathingGrid와 같은 이유 — 모든 item이 context 자리).
constexpr double EqsBatchMinimumDistance = 1.0e-3;

// 유효 item의 투영 항목을 모은다(item 번호 차례 — 12.6절 개정 49, UE는 iterator와 함께 0부터 센다).
// 오류는 질의 저장 실패로 알린다.
bool CollectEqsProjection(EnvQueryInstance& query, const EnvQueryRuntimeTest& test,
                          const Vec3d& offset, Array<NavProjectionWork>& work,
                          Array<usize>& itemIndices) noexcept {
    for (usize index = 0; index < query.items.Size(); ++index) {
        if (query.items[index].discarded) {
            continue;
        }

        NavProjectionWork item;
        item.point = test.ItemLocation(query, index) + offset;
        if (auto pushed = work.TryPushBack(item); !pushed) {
            query.FailStorage(pushed.Error());
            return false;
        }

        if (auto pushed = itemIndices.TryPushBack(index); !pushed) {
            query.FailStorage(pushed.Error());
            return false;
        }
    }

    return true;
}

// item 번호의 투영 항목 칸이다(없으면 itemIndices 크기). cursor는 앞으로만 간다(iterator가 번호
// 차례로 돈다).
usize EqsProjectionSlot(const Array<usize>& itemIndices, usize item, usize& cursor) noexcept {
    while (cursor < itemIndices.Size() && itemIndices[cursor] < item) {
        ++cursor;
    }

    return cursor < itemIndices.Size() && itemIndices[cursor] == item ? cursor : itemIndices.Size();
}

// --- Project ---

class ProjectRuntime final : public EnvQueryRuntimeTest {
public:
    explicit ProjectRuntime(Allocator& allocator) noexcept
        : EnvQueryRuntimeTest(allocator, EnvTestCost::Medium, EnvQueryItemTypeVectorBase::Get()),
          projection(allocator) {
    }

    void RunTest(EnvQueryInstance& query) const noexcept override {
        if (query.owner.IsNull()) {
            return;
        }

        if (projection.mode == EnvQueryTrace::Navigation) {
            RunNavigation(query);
        } else if (projection.mode == EnvQueryTrace::GeometryByChannel ||
                   projection.mode == EnvQueryTrace::GeometryByProfile) {
            RunGeometry(query);
        }
    }

    void DescribeDetailsTo(const EnvQueryDescribeContext& context,
                           StringBuilderBase& out) const noexcept override {
        eqs_text::AppendTraceTarget(context, projection, out);
        out.Append(", ");
        AppendRules(context, "projected", out);
    }

    eqs_trace::EnvTraceRuntime projection;

private:
    // Point item이면(파생 포함) 값을 바꾼다(Actor·VectorBase는 검사만 — UE).
    static bool PointItems(const EnvQueryInstance& query) noexcept {
        return query.itemType != nullptr && query.itemType->IsChildOf(EnvQueryItemTypePoint::Get());
    }

    // 물리 투영이다(UE RunPhysProjection hit 표 판 — Keep).
    void RunGeometry(EnvQueryInstance& query) const noexcept {
        const bool wanted = BoolValue().Value(query.BindContext());
        const bool pointItems = PointItems(query);
        Array<NavProjectionWork> work(query.ScratchAllocator());
        Array<usize> itemIndices(query.ScratchAllocator());
        if (!CollectEqsProjection(query, *this, Vec3d::Zero(), work, itemIndices)) {
            return;
        }

        Array<NavLocation> points(query.ScratchAllocator());
        if (auto reserved = points.TryReserve(work.Size()); !reserved) {
            query.FailStorage(reserved.Error());
            return;
        }

        for (const NavProjectionWork& item : work) {
            (void)points.TryPushBack(NavLocation{item.point, InvalidNavPolyRef});
        }

        Array<uint8> hits(query.ScratchAllocator());
        eqs_trace::RunPhysProjection(query, projection, points, eqs_trace::EqsTraceMode::Keep,
                                     &hits);
        usize cursor = 0;
        for (EnvQueryItemIterator it(*this, query); it; ++it) {
            const usize slot = EqsProjectionSlot(itemIndices, it.Index(), cursor);
            const bool projected = slot < hits.Size() && hits[slot] != 0;
            if (projected && pointItems) {
                uint8* raw = query.rawData.Data() + query.items[it.Index()].dataOffset;
                EnvQueryItemTypePoint::SetValue(raw, points[slot]);
            }

            it.SetScore(Purpose(), FilterType(), projected, wanted);
        }
    }

    // navmesh 투영이다(UE BatchProjectPoints).
    void RunNavigation(EnvQueryInstance& query) const noexcept {
        NavigationSystem* navigation = query.GetWorld().GetNavigationSystem();
        const Optional<NavAgentProperties> agent = eqs_trace::FindEqsNavAgent(query, Guid{});
        if (navigation == nullptr || !agent.HasValue()) {
            return;
        }

        const bool wanted = BoolValue().Value(query.BindContext());
        const bool pointItems = PointItems(query);
        const Vec3d offset =
            projection.projectDown == projection.projectUp
                ? Vec3d::Zero()
                : Vec3d(0.0, 0.0, (projection.projectUp - projection.projectDown) / 2.0f);
        Array<NavProjectionWork> work(query.ScratchAllocator());
        Array<usize> itemIndices(query.ScratchAllocator());
        if (!CollectEqsProjection(query, *this, offset, work, itemIndices)) {
            return;
        }

        const Vec3d extent(projection.extentX, projection.extentX,
                           (projection.projectDown + projection.projectUp) / 2.0f);
        // 질의 실패는 모든 item 투영 실패다(원인 Warning).
        (void)eqs_trace::ReportEqsNavQuery(
            query, "projection",
            navigation->BatchProjectPoints(Span<NavProjectionWork>(work.Data(), work.Size()),
                                           extent, agent.Value(), projection.Filter()));
        const Vec3d lift(0.0, 0.0, static_cast<double>(projection.postProjectionVerticalOffset));
        usize cursor = 0;
        for (EnvQueryItemIterator it(*this, query); it; ++it) {
            const usize slot = EqsProjectionSlot(itemIndices, it.Index(), cursor);
            const bool projected = slot < work.Size() && work[slot].projected;
            if (projected && pointItems) {
                uint8* raw = query.rawData.Data() + query.items[it.Index()].dataOffset;
                EnvQueryItemTypePoint::SetValue(
                    raw,
                    NavLocation{work[slot].location.location + lift, work[slot].location.polyRef});
            }

            it.SetScore(Purpose(), FilterType(), projected, wanted);
        }
    }
};

// --- Pathfinding ---

class PathfindingRuntime : public EnvQueryRuntimeTest {
public:
    explicit PathfindingRuntime(Allocator& allocator) noexcept
        : EnvQueryRuntimeTest(allocator, EnvTestCost::High, EnvQueryItemTypeVectorBase::Get()),
          filter(allocator) {
    }

    void RunTest(EnvQueryInstance& query) const noexcept override {
        const AiDataProviderBindContext bind = query.BindContext();
        const bool wantsPath = BoolValue().Value(bind);
        const bool fromContext = pathFromContext.Value(bind);
        const bool discardFailed = skipUnreachable.Value(bind);
        const float low = FloatValueMin().Value(bind);
        const float high = FloatValueMax().Value(bind);
        NavigationSystem* navigation = query.GetWorld().GetNavigationSystem();
        if (navigation == nullptr || query.owner.IsNull()) {
            return;
        }

        const Optional<NavAgentProperties> agent =
            eqs_trace::FindEqsNavAgent(query, navDataOverrideContext);
        if (!agent.HasValue()) {
            return;
        }

        Array<Vec3d> contexts(query.ScratchAllocator());
        if (!query.PrepareContext(context, contexts)) {
            return;
        }

        const bool floatValues = testMode != EnvTestPathfinding::PathExist;
        for (EnvQueryItemIterator it(*this, query); it; ++it) {
            const Vec3d item = ItemLocation(query, it.Index());
            for (const Vec3d& at : contexts) {
                NavPathQuery path;
                // pathFromContext는 context → item이다(UE TestPathTo·FindPath*To).
                path.start = fromContext ? at : item;
                path.end = fromContext ? item : at;
                path.filter = Filter();
                path.allowPartialPaths = false;
                const NavPathResult found = navigation->FindPath(path, agent.Value());
                const bool success = found.result == NavQueryResult::Success;
                if (!floatValues) {
                    it.SetScore(Purpose(), FilterType(), success, wantsPath);
                    continue;
                }

                float value = EnvQueryBigNumber;
                if (success) {
                    value = static_cast<float>(testMode == EnvTestPathfinding::PathLength
                                                   ? found.path.Length()
                                                   : found.path.cost);
                }

                it.SetScore(Purpose(), FilterType(), value, low, high);
                if (discardFailed && value >= EnvQueryBigNumber) {
                    it.ForceItemState(EnvItemStatus::Failed);
                }
            }
        }
    }

    void DescribeTo(const EnvQueryDescribeContext& describe,
                    StringBuilderBase& out) const noexcept override {
        out.AppendFormat("{}: {} ", NodeName(), ModeText());
        eqs_text::AppendFromOrTo(describe, pathFromContext, context, out);
    }

    void DescribeDetailsTo(const EnvQueryDescribeContext& describe,
                           StringBuilderBase& out) const noexcept override {
        // PathExist는 이 설정을 쓰지 않는다.
        if (testMode != EnvTestPathfinding::PathExist &&
            (skipUnreachable.IsDynamic() || skipUnreachable.defaultValue)) {
            // 점수만 매기는 시험은 길이 없는 item을 버리지 않는다.
            out.Append(IsFiltering() ? "discard unreachable" : "score unreachable as 0");
            if (skipUnreachable.IsDynamic()) {
                out.Append(": ");
                eqs_text::AppendValue(describe, skipUnreachable, out);
            }

            out.Append(", ");
        }

        AppendRules(describe, "existing path", out);
    }

    const NavQueryFilter* Filter() const noexcept {
        return useFilter ? &filter : nullptr;
    }

    // 에셋 값을 옮긴다. 오류: 할당 실패.
    Result<void> CopyFrom(const EnvQueryTestPathfinding& asset, Allocator& allocator) noexcept {
        testMode = asset.testMode;
        context = asset.context;
        navDataOverrideContext = asset.navDataOverrideContext;
        useFilter = asset.useNavigationFilter;
        if (auto copied = filter.TryCopyFrom(asset.navigationFilter); !copied) {
            return copied;
        }

        if (auto copied = pathFromContext.TryCopyFrom(asset.pathFromContext, allocator); !copied) {
            return copied;
        }

        return skipUnreachable.TryCopyFrom(asset.skipUnreachable, allocator);
    }

    AiDataProviderBoolValue pathFromContext;
    AiDataProviderBoolValue skipUnreachable;
    NavQueryFilter filter;
    Guid context;
    Guid navDataOverrideContext;
    EnvTestPathfinding testMode = EnvTestPathfinding::PathExist;
    bool useFilter = false;

private:
    StringView ModeText() const noexcept {
        switch (testMode) {
        case EnvTestPathfinding::PathCost:
            return "PathCost";
        case EnvTestPathfinding::PathLength:
            return "PathLength";
        case EnvTestPathfinding::PathExist:
            break;
        }

        return "PathExist";
    }
};

// --- PathfindingBatch ---

class PathfindingBatchRuntime final : public PathfindingRuntime {
public:
    explicit PathfindingBatchRuntime(Allocator& allocator) noexcept
        : PathfindingRuntime(allocator) {
    }

    void DescribeTo(const EnvQueryDescribeContext& describe,
                    StringBuilderBase& out) const noexcept override {
        PathfindingRuntime::DescribeTo(describe, out);
        out.Append(" [batch]");
    }

    void RunTest(EnvQueryInstance& query) const noexcept override {
        const AiDataProviderBindContext bind = query.BindContext();
        const bool wantsPath = BoolValue().Value(bind);
        // UE는 item → context일 때 filter backtracking을 켠다(Rocks에 없다 — 12.9절 차이 4).
        (void)pathFromContext.Value(bind);
        const bool discardFailed = skipUnreachable.Value(bind);
        const float low = FloatValueMin().Value(bind);
        const float high = FloatValueMax().Value(bind);
        const double multiplier = static_cast<double>(scanRangeMultiplier.Value(bind));
        NavigationSystem* navigation = query.GetWorld().GetNavigationSystem();
        if (navigation == nullptr || query.owner.IsNull()) {
            return;
        }

        const Optional<NavAgentProperties> agent =
            eqs_trace::FindEqsNavAgent(query, navDataOverrideContext);
        if (!agent.HasValue()) {
            return;
        }

        Array<Vec3d> contexts(query.ScratchAllocator());
        if (!query.PrepareContext(context, contexts)) {
            return;
        }

        // 유효 item을 navmesh 기본 범위로 투영하고 context마다 가장 먼 거리를 잰다.
        Array<NavProjectionWork> work(query.ScratchAllocator());
        Array<usize> itemIndices(query.ScratchAllocator());
        if (!CollectEqsProjection(query, *this, Vec3d::Zero(), work, itemIndices)) {
            return;
        }

        (void)eqs_trace::ReportEqsNavQuery(
            query, "projection",
            navigation->BatchProjectPoints(Span<NavProjectionWork>(work.Data(), work.Size()), {},
                                           agent.Value(), Filter()));
        Array<NavPathingDistanceResult> reaches(query.ScratchAllocator());
        for (const Vec3d& at : contexts) {
            double farthest = 0.0;
            for (const NavProjectionWork& item : work) {
                farthest = math::Max(farthest, DistanceSquared(item.point, at));
            }

            auto added = reaches.TryEmplaceBack(query.ScratchAllocator());
            if (!added) {
                query.FailStorage(added.Error());
                return;
            }

            const double distance =
                math::Max(math::Sqrt(farthest) * multiplier, EqsBatchMinimumDistance);
            if (auto searched = navigation->SearchPathingDistance(at, distance, *added.Value(),
                                                                  agent.Value(), Filter());
                !searched) {
                (void)eqs_trace::ReportEqsNavQuery(query, "path distance search", searched);

                return;
            }
        }

        const bool floatValues = testMode != EnvTestPathfinding::PathExist;
        usize cursor = 0;
        EnvQueryItemIterator it(*this, query);
        for (it.IgnoreTimeLimit(); it; ++it) {
            const usize slot = EqsProjectionSlot(itemIndices, it.Index(), cursor);
            const bool projected = slot < work.Size() && work[slot].projected;
            for (const NavPathingDistanceResult& reach : reaches) {
                const NavPathingDistanceNode* node =
                    projected ? reach.Find(work[slot].location.polyRef) : nullptr;
                if (!floatValues) {
                    it.SetScore(Purpose(), FilterType(), node != nullptr, wantsPath);
                    continue;
                }

                float value = EnvQueryBigNumber;
                if (node != nullptr) {
                    // 비용은 node 거리, 길이는 node 거리 + 투영 점까지 마지막 구간이다(UE).
                    value = static_cast<float>(
                        testMode == EnvTestPathfinding::PathLength
                            ? node->distance +
                                  Distance(node->position, work[slot].location.location)
                            : node->distance);
                }

                it.SetScore(Purpose(), FilterType(), value, low, high);
                if (discardFailed && value >= EnvQueryBigNumber) {
                    it.ForceItemState(EnvItemStatus::Failed);
                }
            }
        }
    }

    AiDataProviderFloatValue scanRangeMultiplier;
};

} // namespace

EnvQueryTestProject::EnvQueryTestProject(Allocator& allocator) noexcept
    : EnvQueryTest(allocator), projectionData(allocator) {
    SetWorkOnBoolValues();
    // UE 생성자: Navigation 투영, 수평 범위 0, 끌 수 없음.
    projectionData.traceMode = EnvQueryTrace::Navigation;
    projectionData.extentX = 0.0f;
#if ROCKS_WITH_EDITOR_DATA
    projectionData.canProjectDown = true;
    projectionData.canDisableTrace = false;
#endif
}

Result<UniquePtr<EnvQueryRuntimeTest>>
EnvQueryTestProject::CreateRuntimeTest(EnvQueryBuildContext& context) const noexcept {
    using Created = Result<UniquePtr<EnvQueryRuntimeTest>>;
    auto made =
        UniquePtr<ProjectRuntime>::TryMake(context.NodeAllocator(), context.NodeAllocator());
    if (!made) {
        return Created::Failure(made.Error());
    }

    if (auto copied = made.Value()->projection.CopyFrom(projectionData, context); !copied) {
        return Created::Failure(copied.Error());
    }

    return Created::Success(UniquePtr<EnvQueryRuntimeTest>(Move(made.Value())));
}

EnvQueryTestPathfinding::EnvQueryTestPathfinding(Allocator& allocator) noexcept
    : EnvQueryTest(allocator), context(GeneratedType<EnvQueryContextQuerier>::Id()),
      navigationFilter(allocator) {
    SetWorkOnBoolValues();
    pathFromContext.defaultValue = true;
    skipUnreachable.defaultValue = true;
    floatValueMin.defaultValue = EqsPathfindingDefaultThreshold;
    floatValueMax.defaultValue = EqsPathfindingDefaultThreshold;
}

void EnvQueryTestPathfinding::ResolveValueKind(
    EnvTestFilterType& runtimeFilterType,
    EnvTestScoreEquation& runtimeScoringEquation) const noexcept {
    if (testMode != EnvTestPathfinding::PathExist) {
        if (runtimeFilterType == EnvTestFilterType::Match) {
            runtimeFilterType = EnvTestFilterType::Range;
        }

        return;
    }

    runtimeFilterType = EnvTestFilterType::Match;
    runtimeScoringEquation = EnvTestScoreEquation::Constant;
}

Result<UniquePtr<EnvQueryRuntimeTest>>
EnvQueryTestPathfinding::CreateRuntimeTest(EnvQueryBuildContext& build) const noexcept {
    using Created = Result<UniquePtr<EnvQueryRuntimeTest>>;
    if (auto checked = build.CheckContextType(context, "context"); !checked) {
        return Created::Failure(checked.Error());
    }

    if (auto checked = build.CheckContextType(navDataOverrideContext, "navDataOverrideContext");
        !checked) {
        return Created::Failure(checked.Error());
    }

    auto made =
        UniquePtr<PathfindingRuntime>::TryMake(build.NodeAllocator(), build.NodeAllocator());
    if (!made) {
        return Created::Failure(made.Error());
    }

    if (auto copied = made.Value()->CopyFrom(*this, build.NodeAllocator()); !copied) {
        return Created::Failure(copied.Error());
    }

    return Created::Success(UniquePtr<EnvQueryRuntimeTest>(Move(made.Value())));
}

EnvQueryTestPathfindingBatch::EnvQueryTestPathfindingBatch(Allocator& allocator) noexcept
    : EnvQueryTestPathfinding(allocator) {
    scanRangeMultiplier.defaultValue = EqsPathfindingBatchMultiplier;
}

Result<UniquePtr<EnvQueryRuntimeTest>>
EnvQueryTestPathfindingBatch::CreateRuntimeTest(EnvQueryBuildContext& build) const noexcept {
    using Created = Result<UniquePtr<EnvQueryRuntimeTest>>;
    if (auto checked = build.CheckContextType(context, "context"); !checked) {
        return Created::Failure(checked.Error());
    }

    if (auto checked = build.CheckContextType(navDataOverrideContext, "navDataOverrideContext");
        !checked) {
        return Created::Failure(checked.Error());
    }

    auto made =
        UniquePtr<PathfindingBatchRuntime>::TryMake(build.NodeAllocator(), build.NodeAllocator());
    if (!made) {
        return Created::Failure(made.Error());
    }

    if (auto copied = made.Value()->CopyFrom(*this, build.NodeAllocator()); !copied) {
        return Created::Failure(copied.Error());
    }

    if (auto copied = made.Value()->scanRangeMultiplier.TryCopyFrom(scanRangeMultiplier,
                                                                    build.NodeAllocator());
        !copied) {
        return Created::Failure(copied.Error());
    }

    return Created::Success(UniquePtr<EnvQueryRuntimeTest>(Move(made.Value())));
}

} // namespace rocks
