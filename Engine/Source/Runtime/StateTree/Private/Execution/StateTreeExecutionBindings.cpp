#include "StateTreeExecutionCore.h"
#include "../StateTreeLog.h"

#include <Object/PropertyBag.h>
#include <Object/RuntimeTypeOps.h>
#include <Object/ValueLocation.h>
#include <Platform/Fatal.h>
#include <PropertyBinding/PropertyCopyValues.h>
#include <StateTree/Runtime/StateTreeRuntimeEvaluator.h>
#include <StateTree/Runtime/StateTreeRuntimeTask.h>

// property binding 실행 복사다(UE CopyBatchInternal·CopyAllBindingsOnActiveInstances —
// Docs/Design/StateTree 7.8·7.9절). 묶음은 늘 소스 자리를 검사한다.
namespace rocks {

namespace {

StringView StateTreeMissName(ValueLocationMissReason reason) noexcept {
    switch (reason) {
    case ValueLocationMissReason::ArrayIndexOutOfRange:
        return "ArrayIndexOutOfRange";
    case ValueLocationMissReason::InstancedTypeMismatch:
        return "InstancedTypeMismatch";
    case ValueLocationMissReason::BagLayoutMismatch:
        return "BagLayoutMismatch";
    default:
        return "None";
    }
}

// 매개변수 묶음 소스의 root 값(배치 struct 값)이다. 묶음 자리가 없으면 거짓이다. 자리는 늘 template
// 기본값과 같은 배치라 형식이 다르면 내부 오류다.
bool OpenParameterSource(PropertyBag* parameters, TypeId type, void*& memory) noexcept {
    if (parameters == nullptr || parameters->IsEmpty()) {
        return false;
    }

    if (parameters->StructType().Id() != type) {
        platform::Fatal("StateTree binding parameter layout changed");
    }

    memory = parameters->Data();
    return true;
}

} // namespace

bool StateTreeExecutionContext::CopyInputBindings() noexcept {
    StateTreeExecutionCore* const core = CallbackCore();
    if (core == nullptr) {
        ReportOutsideCallback("CopyInputBindings");
        return false;
    }

    return core->CopyCurrentBindings(currentNode_->BindingsBatch());
}

bool StateTreeExecutionContext::CopyOutputBindings() noexcept {
    StateTreeExecutionCore* const core = CallbackCore();
    if (core == nullptr) {
        ReportOutsideCallback("CopyOutputBindings");
        return false;
    }

    return core->CopyCurrentBindings(currentNode_->OutputBindingsBatch());
}

bool StateTreeExecutionCore::CopyInputs(const StateTreeRuntimeNode& node) noexcept {
    const StateTreeIndex16 batch = node.BindingsBatch();
    return !batch.IsValid() ||
           CopyBatch(batch, BindingTarget(node)) == StateTreeCopyBatchResult::Copied;
}

void StateTreeExecutionCore::CopyOutputs(const StateTreeRuntimeNode& node) noexcept {
    const StateTreeIndex16 batch = node.OutputBindingsBatch();
    if (batch.IsValid()) {
        static_cast<void>(CopyBatch(batch, BindingTarget(node)));
    }
}

bool StateTreeExecutionCore::CopyCurrentBindings(StateTreeIndex16 batch) noexcept {
    if (!batch.IsValid()) {
        return true;
    }

    // 평가가 끝난 condition·consideration에는 복사할 instance가 없다.
    const StateTreeRuntimeNode& node = *context_.currentNode_;
    if (context_.afterEvaluation_ && StateTreeIsEvaluationNode(node.Kind())) {
        return false;
    }

    return CopyBatch(batch, BindingTarget(node)) == StateTreeCopyBatchResult::Copied;
}

void StateTreeExecutionCore::CopyGlobalBindingsOnExit() noexcept {
    // 들어가기를 받은 노드만(번호 ≤ activeNodeIndex), 꺼진 task도 복사한다(UE :3245–3332).
    const uint32 evaluatorsEnd =
        static_cast<uint32>(templ_->EvaluatorsBegin()) + templ_->EvaluatorsNum();
    for (uint32 nodeIndex = templ_->EvaluatorsBegin(); nodeIndex < evaluatorsEnd; ++nodeIndex) {
        if (HasEntered(tree_->activeNodeIndex, nodeIndex)) {
            static_cast<void>(CopyInputs(EvaluatorAt(nodeIndex)));
        }
    }

    const uint32 globalsEnd =
        static_cast<uint32>(templ_->GlobalTasksBegin()) + templ_->GlobalTasksNum();
    for (uint32 nodeIndex = templ_->GlobalTasksBegin(); nodeIndex < globalsEnd; ++nodeIndex) {
        const StateTreeRuntimeTask& task = TaskAt(nodeIndex);
        if (HasEntered(tree_->activeNodeIndex, nodeIndex) &&
            task.ShouldCopyBoundPropertiesOnExitState()) {
            static_cast<void>(CopyInputs(task));
        }
    }
}

void StateTreeExecutionCore::CopyAllBindingsOnExit() noexcept {
    CopyGlobalBindingsOnExit();
    const StateTreeActiveStates& active = state_.activeStates;
    for (uint32 index = 0; index < active.Num(); ++index) {
        const TreeScope tree(*this, active.TreeOf(index));
        if (index != 0 && active.BeginsTree(index)) {
            CopyGlobalBindingsOnExit();
        }

        const StateTreeCompactState& state = StateOf(active[index].state);
        CopyLinkedParameters(active[index].state);
        const uint32 tasksEnd = static_cast<uint32>(state.tasksBegin) + state.tasksNum;
        const StateTreeExecutionFrame& frame = FrameOf(index);
        for (uint32 nodeIndex = state.tasksBegin; nodeIndex < tasksEnd; ++nodeIndex) {
            const StateTreeRuntimeTask& task = TaskAt(nodeIndex);
            if (HasEntered(frame.activeNodeIndex, nodeIndex) &&
                task.ShouldCopyBoundPropertiesOnExitState()) {
                static_cast<void>(CopyInputs(task));
            }
        }
    }
}

StateTreeCopyBatchResult StateTreeExecutionCore::CopyBatch(StateTreeIndex16 batch,
                                                           void* target) noexcept {
    const Span<const StateTreeCopyBatch> batches = templ_->CopyBatches();
    if (batch.value >= batches.Size()) {
        platform::Fatal("StateTree copy batch is out of range");
    }

    const StateTreeCopyBatch& range = batches[batch.value];
    if (!range.HasFunctions()) {
        return CopyRange(range, target);
    }

    const FunctionScope scope(*this, range);
    if (!scope.IsReady()) {
        RequestStop(StateTreeRunStatus::Failed);
        return StateTreeCopyBatchResult::Failed;
    }

    return ExecuteFunctions() ? CopyRange(range, target) : StateTreeCopyBatchResult::Failed;
}

StateTreeCopyBatchResult StateTreeExecutionCore::CopyRange(const StateTreeCopyBatch& range,
                                                           void* target) noexcept {
    const Span<const StateTreePropertyCopy> copies = templ_->Copies();
    StateTreeCopyBatchResult result = StateTreeCopyBatchResult::Copied;
    for (uint32 index = range.begin; index < range.end; ++index) {
        const StateTreePropertyCopy& copy = copies[index];
        void* sourceRoot = nullptr;
        ObjectHandle object;
        // 7.9절: 소스 자리가 무효면 그 복사만 빼고 나머지는 계속한다(UE 활성 경로 — 빈 선택 문맥
        // data 하나가 같은 노드의 다른 입력을 막지 않는다).
        if (!FindSourceRoot(copy.sourceHandle, copy.sourceType, sourceRoot, object)) {
            result = StateTreeCopyBatchResult::Skipped;
            continue;
        }

        const StateTreeCopyBatchResult copied =
            copy.objectHopsCount != 0 ? CopyFromObject(index, sourceRoot, object, target)
                                      : CopyValue(index, sourceRoot, object, target);
        if (copied == StateTreeCopyBatchResult::Failed) {
            return copied;
        }

        if (copied == StateTreeCopyBatchResult::Skipped) {
            result = copied;
        }
    }

    return result;
}

StateTreeCopyBatchResult StateTreeExecutionCore::CopyValue(uint32 index, void* sourceRoot,
                                                           ObjectHandle object,
                                                           void* target) noexcept {
    const StateTreePropertyCopy& copy = templ_->Copies()[index];
    const Span<const ValueLocationStep> steps = templ_->CopySteps();
    // 복사 방향의 끝이다(출력 binding은 대상 노드 instance → 소스 자리).
    const PropertyCopyEnd& from = copy.output ? copy.target : copy.source;
    const PropertyCopyEnd& to = copy.output ? copy.source : copy.target;
    void* const fromRoot = copy.output ? target : sourceRoot;
    void* const toRoot = copy.output ? sourceRoot : target;
    const bool ofObject =
        copy.kind == PropertyCopyKind::ObjectHandle || copy.kind == PropertyCopyKind::ObjectSoft;
    if (fromRoot == nullptr && !ofObject) {
        platform::Fatal("StateTree binding object source is not an object copy");
    }

    ValueLocationMiss miss;
    void* const fromValue =
        fromRoot != nullptr
            ? ResolveValueSteps(steps.Slice(from.stepsBegin, from.stepsCount), fromRoot, &miss)
            : nullptr;
    const bool found = fromRoot == nullptr || fromValue != nullptr;
    void* const toValue =
        found ? ResolveValueSteps(steps.Slice(to.stepsBegin, to.stepsCount), toRoot, &miss)
              : nullptr;
    if (toValue == nullptr) {
        Log::Debug(LogStateTree, "State Tree ({Asset}) copy {Index} skipped: {Reason}",
                   templ_->AssetName(), index, StateTreeMissName(miss.reason));
        return StateTreeCopyBatchResult::Skipped;
    }

    if (ofObject && fromValue != nullptr) {
        object = PropertyCopyValues::ReadStrongHandle(fromValue);
    }

    if (copy.kind == PropertyCopyKind::ObjectHandle) {
        PropertyCopyValues::WriteWeakHandle(to, toValue, object);
        return StateTreeCopyBatchResult::Copied;
    }

    const Result<void> written =
        copy.kind == PropertyCopyKind::ObjectSoft
            ? WriteSoftReference(to, toValue, object)
            : PropertyCopyValues::Copy(copy, from, fromValue, to, toValue, data_.allocator_);
    if (written) {
        return StateTreeCopyBatchResult::Copied;
    }

    if (copy.kind == PropertyCopyKind::ObjectSoft && written.Error() != ErrorCode::OutOfMemory) {
        // 패키지 밖 객체이거나 그 사이 사라진 객체다.
        Log::Debug(LogStateTree, "State Tree ({Asset}) copy {Index} skipped: {Reason}",
                   templ_->AssetName(), index, ErrorCodeName(written.Error()));
        return StateTreeCopyBatchResult::Skipped;
    }

    // 7.9절: 실행 중 할당 실패(SRD26).
    Log::Error(LogStateTree, "State Tree ({Asset}) copy {Index} failed: {Code}",
               templ_->AssetName(), index, ErrorCodeName(written.Error()));
    RequestStop(StateTreeRunStatus::Failed);
    return StateTreeCopyBatchResult::Failed;
}

bool StateTreeExecutionCore::IsInNewFrame(StateTreeStateHandle state) const noexcept {
    if (selection_ == nullptr) {
        return false;
    }

    // 점수를 매기는 자식처럼 아직 고르지 않은 상태는 조상이 놓인 frame에 든다.
    const StateTreeActiveStates& selected = selection_->states;
    uint32 index = selected.IndexOf(state, tree_->id);
    while (index >= selected.Num()) {
        state = StateOf(state).parent;
        if (!state.IsValid()) {
            return false;
        }

        index = selected.IndexOf(state, tree_->id);
    }

    const uint32 frame = selected.FrameOf(index);
    if (frame == 0) {
        return selected.Frames()[0].rootState != state_.rootState;
    }

    // 부른 연결 상태, 실행 tree, 뿌리가 그대로면 frame도 그대로다. 유지되는 연결 상태도 전역이 끝난
    // 에셋은 새 tree로 다시 연다(10.12절).
    const StateTreeActiveStates& active = state_.activeStates;
    const uint32 caller =
        active.IndexOfReverse(selected[selected.Frames()[frame].statesBegin - 1u].id);
    if (caller == active.Num()) {
        return true;
    }

    const uint32 activeFrame = active.FrameOf(caller) + 1;
    return activeFrame >= active.Frames().Size() ||
           active.Frames()[activeFrame].tree != selected.Frames()[frame].tree ||
           active.Frames()[activeFrame].rootState != selected.Frames()[frame].rootState;
}

bool StateTreeExecutionCore::FindSourceRoot(StateTreeDataHandle handle, TypeId type, void*& memory,
                                            ObjectHandle& object) noexcept {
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
        if (memory != nullptr && view.Type()->Id() != type) {
            const auto toBase = view.Type()->StructOps().reflectedBase;
            memory = toBase != nullptr ? toBase(memory, type) : nullptr;
        }

        return memory != nullptr;
    }
    case StateTreeDataSourceType::GlobalParameterData:
        return OpenParameterSource(TreeParameters(), type, memory);
    case StateTreeDataSourceType::StateParameterData:
    case StateTreeDataSourceType::SubtreeParameterData:
        return OpenParameterSource(FindStateParameters(handle.state), type, memory);
    case StateTreeDataSourceType::GlobalInstanceData:
    case StateTreeDataSourceType::ActiveInstanceData: {
        // 전역 자리는 frame이 있으면, 활성 자리는 그 상태가 활성이면 있다(UE IsHandleSourceValid).
        if (handle.source == StateTreeDataSourceType::ActiveInstanceData &&
            IsInNewFrame(handle.state)) {
            return false;
        }

        const StateTreeInstanceValue* slot = data_.Slot(handle, *tree_);
        if (slot == nullptr || slot->IsEmpty()) {
            return false;
        }

        if (slot->Type().Id() != type) {
            platform::Fatal("StateTree binding source type changed");
        }

        memory = const_cast<void*>(slot->Data());
        return true;
    }
    case StateTreeDataSourceType::StateEventData:
    case StateTreeDataSourceType::TransitionEventData: {
        // 컴파일이 event를 읽기만 하게 한다(출력 binding·property ref 쓰기 거부 — SRD63).
        const StateTreeEvent* event = handle.source == StateTreeDataSourceType::StateEventData
                                          ? FindStateEvent(handle.state)
                                          : transitionEvent_.Get();
        memory = const_cast<StateTreeEvent*>(event);
        return event != nullptr;
    }
    case StateTreeDataSourceType::EvaluationScopeInstanceData:
        return FindFunctionResult(handle, memory);
    default:
        platform::Fatal("StateTree binding source kind is not supported");
    }
}

void* StateTreeExecutionCore::BindingTarget(const StateTreeRuntimeNode& node) noexcept {
    const StateTreeDataHandle handle = node.InstanceDataHandle();
    void* memory = nullptr;
    if (handle.source == StateTreeDataSourceType::EvaluationScopeInstanceData) {
        // 평가 범위 instance는 그 목록을 평가하는 동안만 산다(부르는 쪽이 만든 뒤 부른다).
        uint8* const scope = ScopeOf(node);
        memory = scope != nullptr ? scope + node.EvaluationScopeOffset() : nullptr;
    } else {
        const StateTreeInstanceValue* slot = data_.Slot(handle, *tree_);
        memory = slot != nullptr && !slot->IsEmpty() ? const_cast<void*>(slot->Data()) : nullptr;
    }

    if (memory == nullptr) {
        platform::Fatal("StateTree binding target instance is missing");
    }

    return memory;
}

} // namespace rocks
