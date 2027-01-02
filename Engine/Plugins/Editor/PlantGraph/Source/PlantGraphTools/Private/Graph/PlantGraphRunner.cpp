#include <Base/NumericLimits.h>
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

// 계획 한 번의 계산이다.
class PlantRun {
public:
    using Warning = PlantValueCache::Warning;

    PlantRun(Allocator& allocator, PlantValueCache& cache, const PlantGraphPlan& plan,
             const CancelToken& cancel, WorkerScheduler* scheduler) noexcept
        : allocator_(allocator), cache_(cache), plan_(plan), cancel_(cancel), scheduler_(scheduler),
          states_(allocator) {
    }

    // 오류: PlantGraphRunner::Run과 같다.
    Result<void> Run(uint32& computedSteps) noexcept {
        if (auto found = FindMissing(); !found) {
            return found;
        }

        for (uint32 index = 0; index < states_.Size(); ++index) {
            if (!states_[index].isMissing) {
                continue;
            }

            if (auto checked = cancel_.CheckCancelled(); !checked) {
                return checked;
            }

            if (auto computed = Compute(index, computedSteps); !computed) {
                return computed;
            }

            // 큰 식물의 중간 결과를 끝까지 쥐지 않는다.
            for (const PlantGraphPlan::StepInput& input : plan_.Steps()[index].inputs) {
                if (states_[input.step].lastReader == index) {
                    states_[input.step].value = PlantValue();
                }
            }
        }

        return Result<void>::Success();
    }

    Result<void> TakeValues(Array<PlantValue>& out) noexcept {
        for (const uint32 target : plan_.Targets()) {
            if (auto added = out.TryPushBack(states_[target].value); !added) {
                out.Clear();
                return added;
            }
        }

        return Result<void>::Success();
    }

    // 지금까지 얻은 경고를 계획의 차례로, 마지막에 실패한 까닭을 넣는다.
    Result<void> TakeProblems(Array<PlantGraphProblem>& out) noexcept {
        Array<Warning> all(allocator_);
        for (const State& state : states_) {
            if (auto added = AddNew(state.warnings.View(), all); !added) {
                return added;
            }
        }

        for (const PlantGraphPlan::Step& step : plan_.Steps()) {
            for (const Warning& warning : all) {
                if (warning.step != step.fingerprint) {
                    continue;
                }

                PlantGraphProblem problem = warning.problem;
                problem.node = step.node;
                problem.graph = step.graph;
                if (auto added = out.TryPushBack(problem); !added) {
                    return added;
                }
            }
        }

        return failure_.kind == PlantGraphProblemKind::None ? Result<void>::Success()
                                                            : out.TryPushBack(failure_);
    }

private:
    static constexpr uint32 None = NumericLimits<uint32>::Max();

    // 단계 하나의 결과다.
    struct State {
        explicit State(Allocator& allocator) noexcept : warnings(allocator) {
        }

        PlantValue value;
        // 이 단계와 그 앞의 모든 단계의 경고다.
        Array<Warning> warnings;
        // 이 값을 마지막으로 읽는 단계다. 결과로 내는 값이면 None이다.
        uint32 lastReader = None;
        bool isNeeded = false;
        bool isMissing = false;
    };

    // 고른 단계부터 거슬러, 기억한 결과가 없어 계산해야 하는 단계를 찾는다.
    Result<void> FindMissing() noexcept {
        const Span<const PlantGraphPlan::Step> steps = plan_.Steps();
        for (usize index = 0; index < steps.Size(); ++index) {
            if (auto added = states_.TryPushBack(State(allocator_)); !added) {
                return added;
            }
        }

        for (const uint32 target : plan_.Targets()) {
            states_[target].isNeeded = true;
        }

        for (usize left = steps.Size(); left > 0; --left) {
            const auto index = static_cast<uint32>(left - 1);
            if (!states_[index].isNeeded) {
                continue;
            }

            auto known = Recall(index);
            if (!known) {
                return Result<void>::Failure(known.Error());
            }

            if (known.Value()) {
                continue;
            }

            states_[index].isMissing = true;
            for (const PlantGraphPlan::StepInput& input : steps[index].inputs) {
                State& source = states_[input.step];
                // 뒤에서부터 오므로 처음 만난 것이 마지막으로 읽는 단계다.
                if (!source.isNeeded) {
                    source.isNeeded = true;
                    source.lastReader = index;
                }
            }
        }

        return Result<void>::Success();
    }

    // 기억한 결과가 있으면 가져오고 true다.
    Result<bool> Recall(uint32 index) noexcept {
        const PlantValueCache::Entry* const known = cache_.Find(plan_.Steps()[index].fingerprint);
        if (known == nullptr) {
            return Result<bool>::Success(false);
        }

        states_[index].value = known->value;
        auto added = states_[index].warnings.TryAppend(known->warnings.View());
        return added ? Result<bool>::Success(true) : Result<bool>::Failure(added.Error());
    }

    Result<void> Compute(uint32 index, uint32& computedSteps) noexcept {
        // 같은 지문의 앞 단계가 방금 계산했을 수 있다.
        if (auto known = Recall(index); !known || known.Value()) {
            return known ? Result<void>::Success() : Result<void>::Failure(known.Error());
        }

        const PlantGraphPlan::Step& step = plan_.Steps()[index];
        State& state = states_[index];
        Array<PlantNodeInput> inputs(allocator_);
        for (const PlantGraphPlan::StepInput& input : step.inputs) {
            const State& source = states_[input.step];
            auto added = inputs.TryPushBack(PlantNodeInput{input.pin, source.value});
            if (added) {
                added = AddNew(source.warnings.View(), state.warnings);
            }

            if (!added) {
                return added;
            }
        }

        Array<PlantGraphProblem> warnings(allocator_);
        PlantNodeCall call{.allocator = allocator_,
                           .inputs = inputs.View(),
                           .cancel = cancel_,
                           .warnings = warnings,
                           .scheduler = scheduler_};
        auto value = step.work->Run(call);
        ++computedSteps;
        if (!value) {
            const PlantGraphProblemKind kind = ProblemOf(value.Error(), call.fault);
            if (kind == PlantGraphProblemKind::None) {
                return Result<void>::Failure(value.Error());
            }

            failure_ = {.kind = kind, .node = step.node, .graph = step.graph, .fault = call.fault};
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        for (const PlantGraphProblem& warning : warnings) {
            if (auto added = state.warnings.TryPushBack({step.fingerprint, warning}); !added) {
                return added;
            }
        }

        cache_.Store(step.fingerprint, value.Value(), state.warnings.View());
        state.value = Move(value.Value());
        return Result<void>::Success();
    }

    // added 가운데 아직 to에 없는 단계의 경고를 더한다. 한 단계의 경고는 늘 함께 다닌다.
    static Result<void> AddNew(Span<const Warning> added, Array<Warning>& to) noexcept {
        const usize before = to.Size();
        for (const Warning& warning : added) {
            bool isKnown = false;
            for (usize index = 0; index < before && !isKnown; ++index) {
                isKnown = to[index].step == warning.step;
            }

            if (isKnown) {
                continue;
            }

            if (auto pushed = to.TryPushBack(warning); !pushed) {
                return pushed;
            }
        }

        return Result<void>::Success();
    }

    Allocator& allocator_;
    PlantValueCache& cache_;
    const PlantGraphPlan& plan_;
    const CancelToken& cancel_;
    WorkerScheduler* scheduler_;
    Array<State> states_;
    PlantGraphProblem failure_;
};

} // namespace

PlantGraphRunner::PlantGraphRunner(Allocator& allocator, usize cacheBytes) noexcept
    : allocator_(allocator), cache_(allocator, cacheBytes) {
}

Result<void> PlantGraphRunner::Run(const PlantGraphPlan& plan, const CancelToken& cancel,
                                   Output& output, WorkerScheduler* scheduler) noexcept {
    output.values.Clear();
    output.problems.Clear();
    output.computedSteps = 0;
    PlantRun run(allocator_, cache_, plan, cancel, scheduler);
    auto ran = run.Run(output.computedSteps);
    if (auto told = run.TakeProblems(output.problems); !told) {
        return told;
    }

    return ran ? run.TakeValues(output.values) : Result<void>::Failure(ran.Error());
}

} // namespace rocks::plant
