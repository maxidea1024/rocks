#include "AnimationBudgetTrace.h"

#include <TraceCapture/TraceCounter.h>

namespace rocks {

namespace {

TraceCounter BudgetPlannedCounter{"animation_budget.planned", TraceCounterKind::Integer};
TraceCounter BudgetFullRateCounter{"animation_budget.full_rate", TraceCounterKind::Integer};
TraceCounter BudgetInterpolatedCounter{"animation_budget.interpolated", TraceCounterKind::Integer};
TraceCounter BudgetEvaluatedCounter{"animation_budget.evaluated", TraceCounterKind::Integer};
TraceCounter BudgetReducedWorkCounter{"animation_budget.reduced_work", TraceCounterKind::Integer};
TraceCounter BudgetSpentCounter{"animation_budget.spent_ms", TraceCounterKind::Float};
TraceCounter BudgetWorkUnitCounter{"animation_budget.work_unit_ms", TraceCounterKind::Float};
TraceCounter BudgetPressureCounter{"animation_budget.pressure", TraceCounterKind::Float};

} // namespace

void TraceAnimationBudget(const AnimationBudgetStats& stats) noexcept {
    BudgetPlannedCounter.Set(stats.planned);
    BudgetFullRateCounter.Set(stats.fullRate);
    BudgetInterpolatedCounter.Set(stats.interpolated);
    BudgetEvaluatedCounter.Set(stats.evaluated);
    BudgetReducedWorkCounter.Set(stats.reducedWork);
    BudgetSpentCounter.SetFloat(static_cast<double>(stats.spentMs));
    BudgetWorkUnitCounter.SetFloat(static_cast<double>(stats.workUnitMs));
    BudgetPressureCounter.SetFloat(static_cast<double>(stats.pressure));
}

int64 TracedPlannedCount() noexcept {
    return BudgetPlannedCounter.Value();
}

} // namespace rocks
