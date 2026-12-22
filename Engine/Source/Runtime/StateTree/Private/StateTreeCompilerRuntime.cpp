#include "StateTreeCompilerInternal.h"
#include "StateTreeLog.h"

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Object/RuntimeTypeOps.h>
#include <StateTree/Execution/StateTreeExecutionTypes.h>
#include <StateTree/Runtime/StateTreeRuntimeNode.h>
#include <StateTree/Runtime/StateTreeRuntimeTask.h>

// StateTree 컴파일 마지막 단계다: 상태 이름, 실행 마커, 평가 범위 배치(UE
// UpdateRuntimeFlags — Docs/Design/StateTree 4.13절·4.15절).
namespace rocks {

namespace {

// 켜진 task 묶음의 실행 마커다(UE UpdateRuntimeFlags).
struct StateTreeRuntimeTaskFlags {
    bool hasTickTasks = false;
    bool hasTickTasksOnlyOnEvents = false;
    bool hasTransitionTasks = false;
    bool cachedRequestTick = false;
    bool cachedRequestTickOnlyOnEvents = false;

    void Add(const StateTreeRuntimeTask& task) noexcept {
        if (!task.TaskEnabled()) {
            return;
        }

        hasTickTasks |= task.ShouldCallTick();
        hasTickTasksOnlyOnEvents |= task.ShouldCallTickOnlyOnEvents();
        hasTransitionTasks |= task.ShouldAffectTransitions();
        if (task.ConsideredForScheduling()) {
            cachedRequestTick |= task.ShouldCallTick() || task.ShouldAffectTransitions();
            cachedRequestTickOnlyOnEvents |= task.ShouldCallTickOnlyOnEvents();
        }
    }
};

static_assert(StateTreeMaxTasksStatusMasks == 1 + StateTreeMaxActiveStates,
              "completion buffers: globals plus at most one new buffer per depth level");

} // namespace

Result<void> StateTreeCompiler::FinishRuntimeData() noexcept {
    // 상태 이름(로그용 실행 데이터).
    if (auto reserved = template_->stateNames_.TryReserve(template_->states_.Size()); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < template_->states_.Size(); ++index) {
        auto appended = AppendStateName(static_cast<uint16>(index));
        if (!appended) {
            return appended;
        }
    }

    // 완료 칸 버퍼 수(4.4절 — 깊이 상한으로 닿을 수 없지만 실행기가 고정 칸을 쓰므로 확인한다).
    for (const StateTreeCompactFrame& frame : template_->frames_.View()) {
        if (frame.numberOfTasksStatusMasks > StateTreeMaxTasksStatusMasks) {
            Log::Error(LogStateTree,
                       "State Tree ({Asset}) needs more than {Limit} completion masks", AssetName(),
                       StateTreeMaxTasksStatusMasks);
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }
    }

    // 상태와 전역 task 실행 마커.
    for (StateTreeCompactState& state : template_->states_.View()) {
        StateTreeRuntimeTaskFlags flags;
        for (uint32 offset = 0; offset < state.tasksNum; ++offset) {
            flags.Add(static_cast<const StateTreeRuntimeTask&>(
                *template_->nodes_[state.tasksBegin + offset]));
        }

        state.hasTickTasks = flags.hasTickTasks;
        state.hasTickTasksOnlyOnEvents = flags.hasTickTasksOnlyOnEvents;
        state.hasTransitionTasks = flags.hasTransitionTasks;
        state.cachedRequestTick = flags.cachedRequestTick;
        state.cachedRequestTickOnlyOnEvents = flags.cachedRequestTickOnlyOnEvents;
    }

    StateTreeRuntimeTaskFlags globalFlags;
    for (uint32 offset = 0; offset < template_->globalTasksNum_; ++offset) {
        globalFlags.Add(static_cast<const StateTreeRuntimeTask&>(
            *template_->nodes_[template_->globalTasksBegin_ + offset]));
    }

    template_->hasGlobalTickTasks_ = globalFlags.hasTickTasks;
    template_->hasGlobalTransitionTasks_ = globalFlags.hasTransitionTasks;
    template_->cachedRequestGlobalTick_ = globalFlags.cachedRequestTick;
    template_->hasGlobalTickTasksOnlyOnEvents_ = globalFlags.hasTickTasksOnlyOnEvents;
    template_->cachedRequestGlobalTickOnlyOnEvents_ = globalFlags.cachedRequestTickOnlyOnEvents;

    auto laid = LayoutEvaluationScopes();
    if (!laid) {
        return laid;
    }

    return LayoutFunctionScopes();
}

Result<void> StateTreeCompiler::LayoutEvaluationScopes() noexcept {
    const auto layout = [this](uint16 begin, uint8 count, uint32& size,
                               uint32& alignment) noexcept {
        auto laid = LayoutEvaluationScope(begin, count, size, alignment);
        if (laid) {
            template_->maxEvaluationScopeSize_ =
                math::Max(template_->maxEvaluationScopeSize_, size);
            template_->maxEvaluationScopeAlignment_ =
                math::Max(template_->maxEvaluationScopeAlignment_, alignment);
        }

        return laid;
    };
    for (StateTreeCompactState& state : template_->states_.View()) {
        auto laid = layout(state.enterConditionsBegin, state.enterConditionsNum,
                           state.enterConditionScopeSize, state.enterConditionScopeAlignment);
        if (!laid) {
            return laid;
        }

        laid = layout(state.considerationsBegin, state.considerationsNum,
                      state.considerationScopeSize, state.considerationScopeAlignment);
        if (!laid) {
            return laid;
        }
    }

    for (StateTreeCompactTransition& transition : template_->transitions_.View()) {
        auto laid = layout(transition.conditionsBegin, transition.conditionsNum,
                           transition.conditionScopeSize, transition.conditionScopeAlignment);
        if (!laid) {
            return laid;
        }
    }

    return Result<void>::Success();
}

Result<void> StateTreeCompiler::LayoutFunctionScopes() noexcept {
    for (StateTreeCopyBatch& batch : template_->copyBatches_.View()) {
        if (!batch.HasFunctions()) {
            continue;
        }

        // 대상 하나의 함수 수는 uint8 안이다(SRD78).
        auto laid = LayoutEvaluationScope(
            batch.functionsBegin, static_cast<uint8>(batch.functionsEnd - batch.functionsBegin),
            batch.functionScopeSize, batch.functionScopeAlignment);
        if (!laid) {
            return laid;
        }

        template_->maxFunctionScopeSize_ =
            math::Max(template_->maxFunctionScopeSize_, batch.functionScopeSize);
        template_->maxFunctionScopeAlignment_ =
            math::Max(template_->maxFunctionScopeAlignment_, batch.functionScopeAlignment);
    }

    return Result<void>::Success();
}

void StateTreeCompiler::SetCustomTickRate(uint16 stateIndex, const StateTreeState& state,
                                          StateTreeCompactState& compact) noexcept {
    if (!state.hasCustomTickRate) {
        return;
    }

    // UE는 음수를 0으로 바꾸고 Warning만 낸다(SRD73).
    if (!math::IsFinite(state.customTickRate) || state.customTickRate < 0.0f) {
        Log::Error(LogStateTree,
                   "State Tree ({Asset}) state ({State}): custom tick rate {Value} has to be "
                   "finite and not negative",
                   AssetName(), StateLabel(stateIndex).View(), state.customTickRate);
        Fail(ErrorCode::InvalidArgument);
        return;
    }

    if (!template_->scheduledTickAllowed_) {
        Log::Warning(LogStateTree,
                     "State Tree ({Asset}) state ({State}): custom tick rate is not used because "
                     "the schema does not allow scheduled ticks",
                     AssetName(), StateLabel(stateIndex).View());
        return;
    }

    compact.hasCustomTickRate = true;
    compact.customTickRate = state.customTickRate;
}

Result<void> StateTreeCompiler::AppendStateName(uint16 stateIndex) noexcept {
    const StateBuild& build = stateBuilds_[stateIndex];
    StateTreeTemplate::TextRange range;
    range.begin = static_cast<uint32>(template_->text_.ByteCount());
    if (!build.source.object->name.IsNone()) {
        auto appended = AppendNodeName(build.source.object->name, template_->text_);
        if (!appended) {
            return appended;
        }
    } else {
        String objectName(allocator_);
        auto named = assets_.GetName(access_, build.handle, objectName);
        if (!named) {
            Log::Error(LogStateTree, "State Tree ({Asset}) state name can't be read ({Code})",
                       AssetName(), ErrorCodeName(named.Error()));
            return named;
        }

        auto appended = template_->text_.TryAppend(objectName.View());
        if (!appended) {
            return Result<void>::Failure(appended.Error());
        }
    }

    range.size = static_cast<uint32>(template_->text_.ByteCount()) - range.begin;
    return template_->stateNames_.TryPushBack(range);
}

Result<void> StateTreeCompiler::LayoutEvaluationScope(uint16 begin, uint8 count, uint32& size,
                                                      uint32& alignment) noexcept {
    // 평가 범위 instance를 목록 순서로 정렬해 쌓는다(UE FMemoryRequirementBuilder).
    uint64 cursor = 0;
    uint32 largest = 1;
    for (uint32 offset = 0; offset < count; ++offset) {
        StateTreeRuntimeNode& node = *template_->nodes_[begin + offset];
        if (node.InstanceDataHandle().source !=
            StateTreeDataSourceType::EvaluationScopeInstanceData) {
            continue;
        }

        const RuntimeStructOps& ops =
            template_->instanceTemplates_[node.InstanceTemplateIndex().value].Type().StructOps();
        const uint64 align = ops.alignment;
        cursor = (cursor + align - 1) / align * align;
        node.evaluationScopeOffset_ = static_cast<uint32>(cursor);
        cursor += ops.size;
        if (cursor > NumericLimits<uint32>::Max()) {
            Log::Error(LogStateTree,
                       "State Tree ({Asset}) node ({Node}) evaluation scope is too large",
                       AssetName(), NodeNameView(node.nodeIndex_));
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        if (ops.alignment > largest) {
            largest = static_cast<uint32>(ops.alignment);
        }
    }

    size = static_cast<uint32>(cursor);
    alignment = largest;
    return Result<void>::Success();
}

} // namespace rocks
