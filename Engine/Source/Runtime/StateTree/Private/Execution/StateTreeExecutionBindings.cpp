#include "StateTreeExecutionCore.h"
#include "../StateTreeCopyValues.h"
#include "../StateTreeLog.h"

#include <Object/RuntimeTypeOps.h>
#include <Object/ValueLocation.h>
#include <Platform/Fatal.h>
#include <StateTree/Runtime/StateTreeRuntimeCondition.h>
#include <StateTree/Runtime/StateTreeRuntimeEvaluator.h>
#include <StateTree/Runtime/StateTreeRuntimeTask.h>

// property binding 실행 복사다(UE CopyBatchInternal·CopyAllBindingsOnActiveInstances —
// Docs/Design/StateTree 7.8·7.9절). 묶음은 늘 소스 자리를 검사한다(UE WithValidation 길).
namespace rocks {

namespace {

StringView StateTreeMissName(ValueLocationMissReason reason) noexcept {
    switch (reason) {
    case ValueLocationMissReason::ArrayIndexOutOfRange:
        return "ArrayIndexOutOfRange";
    case ValueLocationMissReason::InstancedTypeMismatch:
        return "InstancedTypeMismatch";
    default:
        return "None";
    }
}

} // namespace

bool StateTreeExecutionCore::CopyInputs(const StateTreeRuntimeNode& node) noexcept {
    const StateTreeIndex16 batch = node.BindingsBatch();
    return !batch.IsValid() || CopyBatch(batch, BindingTarget(node));
}

void StateTreeExecutionCore::CopyOutputs(const StateTreeRuntimeNode& node) noexcept {
    const StateTreeIndex16 batch = node.OutputBindingsBatch();
    if (batch.IsValid()) {
        static_cast<void>(CopyBatch(batch, BindingTarget(node)));
    }
}

void StateTreeExecutionCore::CopyAllBindingsOnExit() noexcept {
    // 들어가기를 받은 노드만(번호 ≤ activeNodeIndex), 꺼진 task도 복사한다(UE :3245–3332).
    const uint32 evaluatorsEnd =
        static_cast<uint32>(templ_.EvaluatorsBegin()) + templ_.EvaluatorsNum();
    for (uint32 nodeIndex = templ_.EvaluatorsBegin(); nodeIndex < evaluatorsEnd; ++nodeIndex) {
        if (HasEntered(nodeIndex)) {
            static_cast<void>(CopyInputs(EvaluatorAt(nodeIndex)));
        }
    }

    const uint32 globalsEnd =
        static_cast<uint32>(templ_.GlobalTasksBegin()) + templ_.GlobalTasksNum();
    for (uint32 nodeIndex = templ_.GlobalTasksBegin(); nodeIndex < globalsEnd; ++nodeIndex) {
        const StateTreeRuntimeTask& task = TaskAt(nodeIndex);
        if (HasEntered(nodeIndex) && task.ShouldCopyBoundPropertiesOnExitState()) {
            static_cast<void>(CopyInputs(task));
        }
    }

    const StateTreeActiveStates& active = state_.frame.activeStates;
    for (uint32 index = 0; index < active.Num(); ++index) {
        const StateTreeCompactState& state = StateOf(active[index].state);
        const uint32 tasksEnd = static_cast<uint32>(state.tasksBegin) + state.tasksNum;
        for (uint32 nodeIndex = state.tasksBegin; nodeIndex < tasksEnd; ++nodeIndex) {
            const StateTreeRuntimeTask& task = TaskAt(nodeIndex);
            if (HasEntered(nodeIndex) && task.ShouldCopyBoundPropertiesOnExitState()) {
                static_cast<void>(CopyInputs(task));
            }
        }
    }
}

bool StateTreeExecutionCore::CopyBatch(StateTreeIndex16 batch, void* target) noexcept {
    const Span<const StateTreeCopyBatch> batches = templ_.CopyBatches();
    if (batch.value >= batches.Size()) {
        platform::Fatal("StateTree copy batch is out of range");
    }

    const Span<const StateTreePropertyCopy> copies = templ_.Copies();
    const Span<const ValueLocationStep> steps = templ_.CopySteps();
    const StateTreeCopyBatch& range = batches[batch.value];
    bool copied = true;
    for (uint32 index = range.begin; index < range.end; ++index) {
        const StateTreePropertyCopy& copy = copies[index];
        void* sourceRoot = nullptr;
        ObjectHandle object;
        // 7.9절: 소스 자리가 무효면 묶음을 거기서 멈춘다(UE :3388–3396).
        if (!FindSourceRoot(copy, sourceRoot, object)) {
            return false;
        }

        // 복사 방향의 끝이다(출력 binding은 대상 노드 instance → 소스 자리).
        const StateTreeCopyEnd& from = copy.output ? copy.target : copy.source;
        const StateTreeCopyEnd& to = copy.output ? copy.source : copy.target;
        void* const toRoot = copy.output ? sourceRoot : target;
        ValueLocationMiss miss;
        void* fromValue = nullptr;
        if (copy.kind != StateTreeCopyKind::ObjectHandle) {
            void* const fromRoot = copy.output ? target : sourceRoot;
            if (fromRoot == nullptr) {
                platform::Fatal("StateTree binding object source is not an object copy");
            }

            fromValue = ResolveValueSteps(steps.Slice(from.stepsBegin, from.stepsCount), fromRoot,
                                          &miss);
        }

        void* toValue = copy.kind == StateTreeCopyKind::ObjectHandle || fromValue != nullptr
                            ? ResolveValueSteps(steps.Slice(to.stepsBegin, to.stepsCount),
                                                toRoot, &miss)
                            : nullptr;
        if (toValue == nullptr) {
            Log::Debug(LogStateTree, "State Tree ({Asset}) copy {Index} skipped: {Reason}",
                       templ_.AssetName(), index, StateTreeMissName(miss.reason));
            copied = false;
            continue;
        }

        if (copy.kind == StateTreeCopyKind::ObjectHandle) {
            StateTreeCopyValues::WriteWeakHandle(toValue, object);
            continue;
        }

        if (auto written = StateTreeCopyValues::Copy(copy, from, fromValue, to, toValue,
                                                     data_.allocator_);
            !written) {
            // 7.9절: 실행 중 할당 실패(SRD26).
            Log::Error(LogStateTree, "State Tree ({Asset}) copy {Index} failed: {Code}",
                       templ_.AssetName(), index, ErrorCodeName(written.Error()));
            RequestStop(StateTreeRunStatus::Failed);
            return false;
        }
    }

    return copied;
}

bool StateTreeExecutionCore::FindSourceRoot(const StateTreePropertyCopy& copy, void*& memory,
                                            ObjectHandle& object) noexcept {
    const StateTreeDataHandle handle = copy.sourceHandle;
    switch (handle.source) {
    case StateTreeDataSourceType::ContextData: {
        const StateTreeDataView view = context_.ContextView(handle.index);
        if (!view.IsValid()) {
            return false;
        }

        if (view.IsObject()) {
            object = view.Handle();
            return true;
        }

        memory = view.Memory();
        // 파생 struct view는 컴파일 형식 하위 객체로 옮긴다(offset이 0이 아닐 수 있다 — SR2b1).
        if (memory != nullptr && view.Type()->Id() != copy.sourceType) {
            const auto toBase = view.Type()->StructOps().reflectedBase;
            memory = toBase != nullptr ? toBase(memory, copy.sourceType) : nullptr;
        }

        return memory != nullptr;
    }
    case StateTreeDataSourceType::GlobalInstanceData:
    case StateTreeDataSourceType::ActiveInstanceData:
    case StateTreeDataSourceType::StateParameterData: {
        // 전역 자리는 frame이 있으면, 활성 자리는 그 상태가 활성이면 있다(UE IsHandleSourceValid).
        const StateTreeInstanceValue* slot = data_.Slot(handle);
        if (slot == nullptr || slot->IsEmpty()) {
            return false;
        }

        if (slot->Type().Id() != copy.sourceType) {
            platform::Fatal("StateTree binding source type changed");
        }

        memory = const_cast<void*>(slot->Data());
        return true;
    }
    default:
        platform::Fatal("StateTree binding source kind is not supported");
    }
}

void* StateTreeExecutionCore::BindingTarget(const StateTreeRuntimeNode& node) noexcept {
    const StateTreeDataHandle handle = node.InstanceDataHandle();
    void* memory = nullptr;
    if (handle.source == StateTreeDataSourceType::EvaluationScopeInstanceData) {
        // 평가 범위 instance는 그 목록을 평가하는 동안만 산다(부르는 쪽이 만든 뒤 부른다).
        const StateTreeRuntimeCondition& condition =
            static_cast<const StateTreeRuntimeCondition&>(node);
        if (data_.evaluationScope_ != nullptr) {
            memory = static_cast<uint8*>(data_.evaluationScope_) + condition.EvaluationScopeOffset();
        }
    } else {
        const StateTreeInstanceValue* slot = data_.Slot(handle);
        memory = slot != nullptr && !slot->IsEmpty() ? const_cast<void*>(slot->Data()) : nullptr;
    }

    if (memory == nullptr) {
        platform::Fatal("StateTree binding target instance is missing");
    }

    return memory;
}

} // namespace rocks
