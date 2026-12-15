#include <UiBudgetAnalysis/BudgetLaneFrames.h>

namespace rocks::ui::budget {

namespace {

constexpr double BudgetLaneMillisecondsPerSecond = 1000.0;

struct BudgetLaneWindow {
    uint64 begin = 0;
    uint64 end = 0;
};

bool FindBudgetLaneWindow(Span<const TraceModelThread> threads, uint32 measureId, uint32 caseIndex,
                          BudgetLaneWindow& window) noexcept {
    if (measureId == BudgetMissingScopeName) {
        return false;
    }

    uint32 seen = 0;
    for (const TraceModelThread& thread : threads) {
        for (const TraceModelScope& scope : thread.scopes) {
            if (!scope.ended || scope.nameId != measureId) {
                continue;
            }

            if (seen == caseIndex) {
                window = {scope.beginTick, scope.endTick};
                return true;
            }

            ++seen;
        }
    }

    return false;
}

bool IsBudgetResidualScope(const BudgetLaneScopeIds& ids, uint32 nameId) noexcept {
    return nameId != BudgetMissingScopeName && (nameId == ids.submit || nameId == ids.acquire);
}

// 렌더 구간(scopes[render])의 자손을 시작 순서로 훑어 짓기·잔여 tick을 센다. 잔여 구간 안의 자손은
// 다시 세지 않는다. 쓰는 구간에 끝이 없으면 거짓이다.
bool SumBudgetLaneTicks(const Array<TraceModelScope>& scopes, usize render,
                        const BudgetLaneScopeIds& ids, uint64& buildTicks,
                        uint64& residualTicks) noexcept {
    const uint32 depth = scopes[render].depth;
    buildTicks = 0;
    residualTicks = 0;
    // 지금 센 잔여 구간의 깊이다(그 아래 자손은 건너뛴다). 없으면 0 — 자손 깊이는 늘 depth보다
    // 크다.
    uint32 residualDepth = 0;
    for (usize index = render + 1; index < scopes.Size() && scopes[index].depth > depth; ++index) {
        const TraceModelScope& scope = scopes[index];
        if (residualDepth != 0) {
            if (scope.depth > residualDepth) {
                continue;
            }

            residualDepth = 0;
        }

        if (IsBudgetResidualScope(ids, scope.nameId)) {
            if (!scope.ended) {
                return false;
            }

            residualTicks += scope.endTick - scope.beginTick;
            residualDepth = scope.depth;
            continue;
        }

        if (scope.depth == depth + 1 && ids.build != BudgetMissingScopeName &&
            scope.nameId == ids.build) {
            if (!scope.ended) {
                return false;
            }

            buildTicks += scope.endTick - scope.beginTick;
        }
    }

    return true;
}

} // namespace

uint32 FindBudgetScopeNameId(const TraceModel& model, StringView name) noexcept {
    // 같은 id를 거듭 비교하지 않게 마지막으로 아니라고 본 id를 둔다(구간은 같은 이름이 이어진다).
    uint32 rejected = BudgetMissingScopeName;
    for (const TraceModelThread& thread : model.Threads()) {
        for (const TraceModelScope& scope : thread.scopes) {
            if (scope.nameId == rejected) {
                continue;
            }

            if (model.ScopeName(scope.nameId) == name) {
                return scope.nameId;
            }

            rejected = scope.nameId;
        }
    }

    for (const TraceModelGpuScope& scope : model.GpuScopes()) {
        if (scope.nameId == rejected) {
            continue;
        }

        if (model.ScopeName(scope.nameId) == name) {
            return scope.nameId;
        }

        rejected = scope.nameId;
    }

    return BudgetMissingScopeName;
}

BudgetLaneScopeIds FindBudgetLaneScopeIds(const TraceModel& model) noexcept {
    BudgetLaneScopeIds ids;
    ids.measure = FindBudgetScopeNameId(model, BudgetMeasureScope);
    ids.render = FindBudgetScopeNameId(model, BudgetLaneRenderScope);
    ids.build = FindBudgetScopeNameId(model, BudgetLaneBuildScope);
    ids.submit = FindBudgetScopeNameId(model, BudgetGraphSubmitScope);
    ids.acquire = FindBudgetScopeNameId(model, BudgetGraphAcquireScope);
    return ids;
}

Result<void> ReadBudgetLaneFrames(Span<const TraceModelThread> threads,
                                  const BudgetLaneScopeIds& ids, uint32 caseIndex,
                                  uint64 tickFrequency, Array<BudgetLaneFrame>& frames) noexcept {
    frames.Clear();
    if (tickFrequency == 0) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    for (const TraceModelThread& thread : threads) {
        if (thread.lostRecords != 0 || thread.orphanEnds != 0) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }
    }

    BudgetLaneWindow window;
    if (!FindBudgetLaneWindow(threads, ids.measure, caseIndex, window)) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (ids.render == BudgetMissingScopeName) {
        return Result<void>::Success();
    }

    const double millisecondsPerTick =
        BudgetLaneMillisecondsPerSecond / static_cast<double>(tickFrequency);
    for (const TraceModelThread& thread : threads) {
        const Array<TraceModelScope>& scopes = thread.scopes;
        for (usize index = 0; index < scopes.Size(); ++index) {
            const TraceModelScope& render = scopes[index];
            if (render.nameId != ids.render || render.beginTick < window.begin ||
                render.beginTick > window.end) {
                continue;
            }

            if (!render.ended) {
                return Result<void>::Failure(ErrorCode::CorruptData);
            }

            // 창 안에서 시작해 창 뒤에 끝난 구간은 세지 않는다(실행기의 프레임 수 대조가 잡는다).
            if (render.endTick > window.end) {
                continue;
            }

            uint64 buildTicks = 0;
            uint64 residualTicks = 0;
            const uint64 renderTicks = render.endTick - render.beginTick;
            // 자손 구간은 렌더 구간 안에 있으므로 잔여가 렌더보다 길 수 없다(길면 trace가 깨졌다).
            if (!SumBudgetLaneTicks(scopes, index, ids, buildTicks, residualTicks) ||
                residualTicks > renderTicks) {
                return Result<void>::Failure(ErrorCode::CorruptData);
            }

            const BudgetLaneFrame frame{
                .ui = static_cast<double>(renderTicks - residualTicks) * millisecondsPerTick,
                .build = static_cast<double>(buildTicks) * millisecondsPerTick,
                .residual = static_cast<double>(residualTicks) * millisecondsPerTick};
            if (auto added = frames.TryPushBack(frame); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::ui::budget
