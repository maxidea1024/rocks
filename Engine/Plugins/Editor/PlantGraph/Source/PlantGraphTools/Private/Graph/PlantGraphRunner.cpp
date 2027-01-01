#include <Core/Move.h>
#include <PlantGraphTools/Graph/PlantGraphRunner.h>

// 계획의 계산이다(Docs/Design/Foliage 15.5절).
namespace rocks::plant {

namespace {

// 노드의 오류를 사용자에게 알릴 문제로 바꾼다. 문제가 아니면 None이다.
PlantGraphProblemKind ProblemOf(ErrorCode error, PlantSkeletonFault fault) noexcept {
    if (fault != PlantSkeletonFault::None) {
        return fault == PlantSkeletonFault::TooLarge ? PlantGraphProblemKind::TooLarge
                                                     : PlantGraphProblemKind::BrokenResult;
    }

    return error == ErrorCode::NotReady ? PlantGraphProblemKind::NeedsGrowth
                                        : PlantGraphProblemKind::None;
}

Result<void> AddWarnings(Span<const PlantGraphProblem> warnings, const PlantGraphPlan::Step& step,
                         Array<PlantGraphProblem>& problems) noexcept {
    for (PlantGraphProblem warning : warnings) {
        warning.node = step.node;
        warning.graph = step.graph;
        if (auto added = problems.TryPushBack(warning); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace

PlantGraphRunner::PlantGraphRunner(Allocator& allocator, usize cacheBytes) noexcept
    : allocator_(allocator), cache_(allocator, cacheBytes) {
}

Result<PlantValue> PlantGraphRunner::Compute(const PlantGraphPlan::Step& step,
                                             Span<const PlantValue> values,
                                             const CancelToken& cancel, Output& output) noexcept {
    using Computed = Result<PlantValue>;
    if (const PlantValueCache::Entry* const known = cache_.Find(step.fingerprint);
        known != nullptr) {
        auto warned = AddWarnings(known->warnings.View(), step, output.problems);
        return warned ? Computed::Success(known->value) : Computed::Failure(warned.Error());
    }

    Array<PlantValue> inputs(allocator_);
    for (const uint32 input : step.inputs) {
        if (auto added = inputs.TryPushBack(values[input]); !added) {
            return Computed::Failure(added.Error());
        }
    }

    Array<PlantGraphProblem> warnings(allocator_);
    PlantNodeCall call{allocator_, inputs.View(), cancel, warnings};
    auto value = step.work->Run(call);
    ++output.computedSteps;
    if (!value) {
        const PlantGraphProblemKind kind = ProblemOf(value.Error(), call.fault);
        if (kind == PlantGraphProblemKind::None) {
            return value;
        }

        auto added = output.problems.TryPushBack(
            {.kind = kind, .node = step.node, .graph = step.graph, .fault = call.fault});
        return Computed::Failure(added ? ErrorCode::InvalidArgument : added.Error());
    }

    cache_.Store(step.fingerprint, value.Value(), warnings.View());
    if (auto warned = AddWarnings(warnings.View(), step, output.problems); !warned) {
        return Computed::Failure(warned.Error());
    }

    return value;
}

Result<void> PlantGraphRunner::Run(const PlantGraphPlan& plan, const CancelToken& cancel,
                                   Output& output) noexcept {
    output.values.Clear();
    output.problems.Clear();
    output.computedSteps = 0;
    const Span<const PlantGraphPlan::Step> steps = plan.Steps();
    Array<PlantValue> values(allocator_);
    if (auto sized = values.TryResize(steps.Size()); !sized) {
        return sized;
    }

    // 단계마다 그 값을 마지막으로 읽는 단계다. 큰 식물의 중간 결과를 끝까지 쥐지 않는다.
    Array<uint32> lastReaders(allocator_);
    if (auto sized = lastReaders.TryResize(steps.Size()); !sized) {
        return sized;
    }

    const auto stepCount = static_cast<uint32>(steps.Size());
    for (uint32 index = 0; index < stepCount; ++index) {
        for (const uint32 input : steps[index].inputs) {
            lastReaders[input] = index;
        }
    }

    for (const uint32 target : plan.Targets()) {
        lastReaders[target] = stepCount;
    }

    for (uint32 index = 0; index < stepCount; ++index) {
        if (auto checked = cancel.CheckCancelled(); !checked) {
            return checked;
        }

        auto value = Compute(steps[index], values.View(), cancel, output);
        if (!value) {
            return Result<void>::Failure(value.Error());
        }

        values[index] = Move(value.Value());
        for (const uint32 input : steps[index].inputs) {
            if (lastReaders[input] == index) {
                values[input] = PlantValue();
            }
        }
    }

    for (const uint32 target : plan.Targets()) {
        if (auto added = output.values.TryPushBack(values[target]); !added) {
            output.values.Clear();
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::plant
