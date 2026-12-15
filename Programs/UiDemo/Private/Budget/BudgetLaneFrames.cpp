#include "BudgetLaneFrames.h"

#include <TraceAnalysis/TraceModel.h>

namespace rocks::ui::budget {

namespace {

// UiLaneRenderer가 남기는 렌더 lane 구간 이름이다(UiLaneRenderer.cpp).
constexpr StringView BudgetLaneRenderScope = "UiLaneRender";
constexpr StringView BudgetLaneExecuteScope = "UiLaneExecute";
constexpr double BudgetMillisecondsPerSecond = 1000.0;

struct BudgetTickWindow {
    uint64 begin = 0;
    uint64 end = 0;
};

bool FindBudgetMeasureWindow(const TraceModel& model, uint32 caseIndex,
                             BudgetTickWindow& window) noexcept {
    uint32 seen = 0;
    for (const TraceModelThread& thread : model.Threads()) {
        for (const TraceModelScope& scope : thread.scopes) {
            if (!scope.ended || model.ScopeName(scope.nameId) != BudgetMeasureScope) {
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

// first 다음부터 깊이가 parent보다 깊은 동안이 parent의 자손이다(시작 순서). 바로 아래 자식
// 길이의 합을 ticks에 쓴다. 끝 없는 자식이 있으면 거짓이다.
bool SumBudgetChildTicks(const Array<TraceModelScope>& scopes, usize parent,
                         uint64& ticks) noexcept {
    const uint32 depth = scopes[parent].depth;
    ticks = 0;
    for (usize index = parent + 1; index < scopes.Size() && scopes[index].depth > depth; ++index) {
        const TraceModelScope& child = scopes[index];
        if (child.depth != depth + 1) {
            continue;
        }

        if (!child.ended) {
            return false;
        }

        ticks += child.endTick - child.beginTick;
    }

    return true;
}

} // namespace

Result<void> ReadBudgetLaneFrames(const TraceModel& model, uint32 caseIndex,
                                  Array<BudgetLaneFrame>& frames) noexcept {
    frames.Clear();
    const uint64 frequency = model.Decoder().Header().tickFrequency;
    if (frequency == 0) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    for (const TraceModelThread& thread : model.Threads()) {
        if (thread.lostRecords != 0 || thread.orphanEnds != 0) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }
    }

    BudgetTickWindow window;
    if (!FindBudgetMeasureWindow(model, caseIndex, window)) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const double millisecondsPerTick = BudgetMillisecondsPerSecond / static_cast<double>(frequency);
    for (const TraceModelThread& thread : model.Threads()) {
        const Array<TraceModelScope>& scopes = thread.scopes;
        for (usize index = 0; index < scopes.Size(); ++index) {
            const TraceModelScope& render = scopes[index];
            if (render.beginTick < window.begin ||
                model.ScopeName(render.nameId) != BudgetLaneRenderScope) {
                continue;
            }

            if (!render.ended) {
                return Result<void>::Failure(ErrorCode::CorruptData);
            }

            if (render.endTick > window.end) {
                continue;
            }

            uint64 residualTicks = 0;
            for (usize child = index + 1;
                 child < scopes.Size() && scopes[child].depth > render.depth; ++child) {
                const TraceModelScope& execute = scopes[child];
                if (execute.depth != render.depth + 1 ||
                    model.ScopeName(execute.nameId) != BudgetLaneExecuteScope) {
                    continue;
                }

                uint64 passTicks = 0;
                if (!execute.ended || !SumBudgetChildTicks(scopes, child, passTicks)) {
                    return Result<void>::Failure(ErrorCode::CorruptData);
                }

                residualTicks += (execute.endTick - execute.beginTick) - passTicks;
            }

            const uint64 renderTicks = render.endTick - render.beginTick;
            const BudgetLaneFrame frame{
                .ui = static_cast<double>(renderTicks - residualTicks) * millisecondsPerTick,
                .residual = static_cast<double>(residualTicks) * millisecondsPerTick};
            if (auto added = frames.TryPushBack(frame); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::ui::budget
