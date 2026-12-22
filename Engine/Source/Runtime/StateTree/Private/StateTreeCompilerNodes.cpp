#include "StateTreeBindingCompiler.h"
#include "StateTreeCompilerInternal.h"
#include "StateTreeLog.h"

#include <Base/NumericLimits.h>
#include <Object/TypeLease.h>
#include <Object/TypeRegistry.h>
#include <StateTree/Runtime/StateTreeRuntimeTask.h>
#include <StateTree/StateTree.generated.h>
#include <StateTree/StateTreeCompactParameters.generated.h>
#include <StateTree/StateTreeCompactParameters.h>
#include <StateTree/StateTreeEvaluator.generated.h>
#include <StateTree/StateTreeNode.generated.h>
#include <StateTree/StateTreeParameterRef.generated.h>
#include <StateTree/StateTreeParameterRef.h>
#include <StateTree/StateTreeTask.generated.h>

// StateTree 컴파일의 evaluator·전역 task·상태 task·매개변수 자리·노드 하나·완료 mask다(UE
// CreateEvaluators·CreateGlobalTasks·CreateStateTasksAndParameters·CreateNode·CreateTask·
// MakeCompletionTasksMask — Docs/Design/StateTree 3.7절 2·3·4·7, 3.8절).
namespace rocks {

namespace {

// instance 기본값 표 번호 상한이다(16 bit — 0xFFFF는 무효 번호).
constexpr usize StateTreeMaxInstanceTemplates = StateTreeIndex16::InvalidValue;

// 완료 mask 한 칸의 bit 수다(UE FStateTreeTasksCompletionStatus::FMaskType = uint32).
constexpr uint32 StateTreeCompletionMaskBits = 32;

// 상태 하나의 활성 자리 수는 매개변수 하나 + task(≤ 32)라 uint8에 늘 든다(3.7절 4 — SR3가 필요
// event 자리를 더해도 그렇다).
static_assert(1 + StateTreeMaxTasksPerGroup + 1 <= NumericLimits<uint8>::Max());

bool IsParameterReferenceType(const ValueType& type) noexcept {
    return type.kind == ValueKind::Struct &&
           type.type == GeneratedType<StateTreeParameterRef>::Id();
}

// 묶음 멤버의 struct 형식이 매개변수 ref를 담는지다(멤버 자신이 ref인 것은 뺀다).
Result<bool> HoldsParameterReference(TypeRegistry& types, Allocator& allocator,
                                     const PropertyBagPropertyDesc& desc) noexcept {
    using Held = Result<bool>;
    if (desc.valueType != PropertyBagPropertyType::Struct) {
        return Held::Success(false);
    }

    auto lease = types.AcquireValueType(desc.valueTypeId, TypeKind::Struct);
    return lease ? StateTreeBindingCompiler::HoldsType(types, allocator, lease.Value().Schema(),
                                                       IsParameterReferenceType)
                 : Held::Failure(lease.Error());
}

} // namespace

void StateTreeCompiler::CompletionTasks::Add(const StateTreeTask& task) noexcept {
    // 켜져 있고 완료에 드는 task만 bit를 세운다(UE MakeCompletionTasksMask).
    if (task.taskEnabled && task.consideredForCompletion && count < StateTreeCompletionMaskBits) {
        consideredMask |= 1u << count;
    }

    if (task.taskEnabled) {
        ++enabledCount;
    }

    ++count;
}

StateTreeCompiler::CompletionMask
StateTreeCompiler::MakeCompletionMask(uint32 startBit, const CompletionTasks& tasks,
                                      const DiagnosticPlace& where) noexcept {
    // 완료에 드는 task가 없으면 묶음 자신의 bit를 task bit들 위(상대 위치 N)에 세운다.
    uint32 mask = tasks.consideredMask;
    uint32 needed = tasks.count;
    if (mask == 0) {
        needed = tasks.count + 1;
        if (tasks.count < StateTreeCompletionMaskBits) {
            mask = 1u << tasks.count;
        }
    }

    CompletionMask made;
    made.endBit = startBit;
    // UE는 33 bit를 밀어 자기 bit를 잃는다(mask 0 — SRD21).
    if (needed > StateTreeCompletionMaskBits) {
        Log::Error(LogStateTree,
                   "State Tree ({Asset}) {Where} needs more than {Limit} completion bits",
                   AssetName(), WhereText(where).View(), StateTreeCompletionMaskBits);
        Fail(ErrorCode::CapacityExceeded);
        return made;
    }

    const uint32 startBuffer = startBit / StateTreeCompletionMaskBits;
    const uint32 endBit = startBit + needed;
    const uint32 lastBuffer = (endBit - 1) / StateTreeCompletionMaskBits;
    if (lastBuffer != startBuffer) {
        // 다음 uint32의 0 bit에서 시작한다.
        made.mask = mask;
        made.bufferIndex = static_cast<uint8>(lastBuffer);
        made.bitsOffset = 0;
        made.endBit = lastBuffer * StateTreeCompletionMaskBits + needed;
    } else {
        const uint32 offset = startBit % StateTreeCompletionMaskBits;
        made.mask = mask << offset;
        made.bufferIndex = static_cast<uint8>(startBuffer);
        made.bitsOffset = static_cast<uint8>(offset);
        made.endBit = endBit;
    }

    return made;
}

Result<void> StateTreeCompiler::CreateEvaluators() noexcept {
    template_->evaluatorsBegin_ = static_cast<uint16>(template_->nodes_.Size());
    for (const ObjectHandle handle : tree_.object->evaluators.View()) {
        if (handle.IsNull()) {
            Log::Warning(LogStateTree, "State Tree ({Asset}) has a missing evaluator", AssetName());
            continue;
        }

        auto opened = Open<StateTreeEvaluator>(handle);
        if (!opened) {
            return Result<void>::Failure(opened.Error());
        }

        // 전역 자리 번호 = 지금까지의 전역 자리 수다(instance 없는 노드는 자리가 없다 — 3.8절).
        const StateTreeDataHandle slot{StateTreeDataSourceType::GlobalInstanceData,
                                       template_->globalInstanceDataNum_,
                                       StateTreeStateHandle::Invalid()};
        nodeRole_ = NodeRole::Evaluator;
        nodeState_ = NoEditorParent;
        auto created =
            CreateNode(handle, *opened.Value().object, StateTreeNodeKind::Evaluator, slot);
        if (!created) {
            return Result<void>::Failure(created.Error());
        }

        if (created.Value() != nullptr && created.Value()->instanceDataHandle_.IsValid()) {
            ++template_->globalInstanceDataNum_;
        }
    }

    template_->evaluatorsNum_ =
        static_cast<uint16>(template_->nodes_.Size() - template_->evaluatorsBegin_);
    return EndStage();
}

Result<void> StateTreeCompiler::CreateGlobalTasks() noexcept {
    template_->globalTasksBegin_ = static_cast<uint16>(template_->nodes_.Size());
    CompletionTasks completion;
    for (const ObjectHandle handle : tree_.object->globalTasks.View()) {
        if (handle.IsNull()) {
            Log::Warning(LogStateTree, "State Tree ({Asset}) has a missing global task",
                         AssetName());
            continue;
        }

        auto opened = Open<StateTreeTask>(handle);
        if (!opened) {
            return Result<void>::Failure(opened.Error());
        }

        const StateTreeTask& task = *opened.Value().object;
        if (completion.count == StateTreeMaxTasksPerGroup) {
            Log::Error(LogStateTree,
                       "State Tree ({Asset}) exceeds the maximum number of global tasks ({Limit})",
                       AssetName(), StateTreeMaxTasksPerGroup);
            Fail(ErrorCode::CapacityExceeded);
            break;
        }

        const StateTreeDataHandle slot{StateTreeDataSourceType::GlobalInstanceData,
                                       template_->globalInstanceDataNum_,
                                       StateTreeStateHandle::Invalid()};
        nodeRole_ = NodeRole::GlobalTask;
        nodeState_ = NoEditorParent;
        auto created = CreateTask(handle, task, slot);
        if (!created) {
            return Result<void>::Failure(created.Error());
        }

        if (created.Value() != nullptr && created.Value()->instanceDataHandle_.IsValid()) {
            ++template_->globalInstanceDataNum_;
        }

        completion.Add(task);
    }

    template_->globalTasksNum_ =
        static_cast<uint16>(template_->nodes_.Size() - template_->globalTasksBegin_);
    // 전역 task는 시작 bit 0이다(0개여도 자기 bit 하나를 쓴다 — 3.7절).
    const CompletionMask mask = MakeCompletionMask(0, completion, DiagnosticPlace{});
    template_->completionGlobalTasksMask_ = mask.mask;
    globalCompletionEndBit_ = mask.endBit;
    return EndStage();
}

Result<void> StateTreeCompiler::CreateGlobalParameters() noexcept {
    const StateTree& tree = *tree_.object;
    auto copied = CopyParameters(tree.parameters, tree.parametersId, NoEditorParent);
    if (!copied) {
        return Result<void>::Failure(copied.Error());
    }

    template_->defaultParameters_ = Move(copied.Value());
    return Result<void>::Success();
}

Result<PropertyBag> StateTreeCompiler::CopyParameters(const PropertyBag& parameters, const Guid& id,
                                                      uint16 owner) noexcept {
    // 빈 묶음은 id가 없어도 된다(8.3절). 그 밖의 빈 id·겹친 id는 CheckIds가 알린다.
    if (!parameters.IsEmpty() || id != Guid{}) {
        auto pushed = parameterIds_.TryPushBack(StateTreeTemplate::IdEntry{id, owner});
        if (!pushed) {
            return Result<PropertyBag>::Failure(pushed.Error());
        }
    }

    return parameters.TryClone(allocator_);
}

Result<PropertyBag> StateTreeCompiler::MakeStateParameters(uint16 stateIndex) noexcept {
    const StateTreeState& state = *stateBuilds_[stateIndex].source.object;
    auto own = CopyParameters(state.parameters, state.parametersId, stateIndex);
    const StateTreeStateHandle linked = template_->states_[stateIndex].linkedState;
    const StateTreeIndex16 linkedAsset = template_->states_[stateIndex].linkedAssetIndex;
    if (!own || (!linked.IsValid() && !linkedAsset.IsValid())) {
        return own;
    }

    // 서술은 늘 불리는 쪽의 것이다(편집기가 parameters를 늦게 고쳐도 배치가 어긋나지 않는다).
    if (linked.IsValid()) {
        return MakeLinkedParameters(stateIndex, own.Value(),
                                    stateBuilds_[linked.index].source.object->parameters, "subtree",
                                    StateIdLabel(state.linkedSubtree));
    }

    const ObjectHandle asset = template_->linkedAssets_[linkedAsset.value];
    auto opened = Open<StateTree>(asset);
    if (!opened) {
        return Result<PropertyBag>::Failure(opened.Error());
    }

    return MakeLinkedParameters(stateIndex, own.Value(), opened.Value().object->parameters,
                                "linked asset", AssetLabel(asset));
}

Result<PropertyBag> StateTreeCompiler::MakeLinkedParameters(uint16 stateIndex, PropertyBag& own,
                                                            const PropertyBag& source,
                                                            StringView targetKind,
                                                            const String& target) noexcept {
    auto made = source.TryClone(allocator_);
    if (!made) {
        return made;
    }

    auto applied = ApplyParameterOverrides(stateIndex, own, made.Value(), targetKind, target);
    return applied ? Move(made) : Result<PropertyBag>::Failure(applied.Error());
}

Result<void> StateTreeCompiler::ApplyParameterOverrides(uint16 stateIndex, PropertyBag& values,
                                                        PropertyBag& parameters,
                                                        StringView targetKind,
                                                        const String& target) noexcept {
    const StateTreeState& state = *stateBuilds_[stateIndex].source.object;
    Array<PropertyBagPropertyDesc> descs(allocator_);
    Array<Guid> skipped(allocator_);
    for (const Guid& id : state.parameterOverrides.View()) {
        bool repeated = false;
        for (const PropertyBagPropertyDesc& kept : descs.View()) {
            repeated = repeated || kept.id == id;
        }

        for (const Guid& other : skipped.View()) {
            repeated = repeated || other == id;
        }

        if (repeated) {
            continue;
        }

        const PropertyBagPropertyDesc* desc = values.FindDescById(id);
        const PropertyBagPropertyDesc* targetDesc = parameters.FindDescById(id);
        // ref의 형식은 불리는 쪽이 정하고 가리킬 자리는 binding이 정한다(8.7절).
        if (targetDesc != nullptr && targetDesc->valueType == PropertyBagPropertyType::Struct &&
            targetDesc->valueTypeId == GeneratedType<StateTreeParameterRef>::Id()) {
            continue;
        }

        if (desc == nullptr || targetDesc == nullptr) {
            if (auto pushed = skipped.TryPushBack(id); !pushed) {
                return pushed;
            }

            continue;
        }

        auto held = HoldsParameterReference(assets_.Types(), allocator_, *targetDesc);
        if (!held) {
            return Result<void>::Failure(held.Error());
        }

        if (held.Value()) {
            // 값을 통째로 바꾸면 불리는 쪽이 정한 ref의 형식까지 바뀐다.
            Log::Warning(LogStateTree,
                         "State Tree ({Asset}) state ({State}) parameter override {Id} holds a "
                         "property reference. The default value of {Kind} '{Target}' is used",
                         AssetName(), StateLabel(stateIndex).View(), id, targetKind, target.View());
            continue;
        }

        PropertyBagPropertyDesc copy(allocator_);
        if (auto copied = copy.TryCopyFrom(*desc); !copied) {
            return copied;
        }

        if (auto pushed = descs.TryPushBack(Move(copy)); !pushed) {
            return pushed;
        }
    }

    if (!descs.IsEmpty()) {
        // 바꾼 값만 남긴 묶음에서 옮긴다.
        if (auto kept = values.MigrateTo(assets_.Types(), allocator_, descs.View()); !kept) {
            return kept;
        }

        if (auto moved = parameters.CopyMatchingValuesById(values, &skipped); !moved) {
            return moved;
        }
    }

    for (const Guid& id : skipped.View()) {
        Log::Warning(LogStateTree,
                     "State Tree ({Asset}) state ({State}) parameter override {Id} does not match "
                     "{Kind} '{Target}'. The default value is used",
                     AssetName(), StateLabel(stateIndex).View(), id, targetKind, target.View());
    }

    return Result<void>::Success();
}

Result<void> StateTreeCompiler::CreateStateTasksAndParameters() noexcept {
    for (usize index = 0; index < stateBuilds_.Size(); ++index) {
        auto created = CreateStateTasks(static_cast<uint16>(index));
        if (!created) {
            return created;
        }
    }

    return EndStage();
}

Result<void> StateTreeCompiler::CreateStateTasks(uint16 stateIndex) noexcept {
    StateBuild& build = stateBuilds_[stateIndex];
    const StateTreeState& state = *build.source.object;
    StateTreeCompactState& compact = template_->states_[stateIndex];

    // 활성 자리 첫 번호와 완료 시작 bit는 편집 부모가 아니라 frame 안 부모를 따른다(활성 경로
    // 하나의 자리가 이어진다 — 3.7절 4).
    uint32 startBit = globalCompletionEndBit_;
    if (compact.parent.IsValid()) {
        const StateBuild& parent = stateBuilds_[compact.parent.index];
        build.firstSlot = static_cast<uint16>(
            parent.firstSlot + template_->states_[compact.parent.index].instanceDataNum);
        startBit = parent.completionEndBit;
    }

    // 매개변수 자리가 늘 첫 자리다(UE FCompactStateTreeParameters — 3.8절).
    auto parametersType =
        assets_.Types().AcquireStructByNative(NativeTypeKey<StateTreeCompactParameters>());
    if (!parametersType) {
        Log::Error(LogStateTree, "State Tree ({Asset}) parameter type can't be acquired ({Code})",
                   AssetName(), ErrorCodeName(parametersType.Error()));
        return Result<void>::Failure(parametersType.Error());
    }

    auto parameters =
        StateTreeInstanceValue::TryMakeDefault(Move(parametersType.Value()), allocator_);
    if (!parameters) {
        return Result<void>::Failure(parameters.Error());
    }

    auto copied = MakeStateParameters(stateIndex);
    if (!copied) {
        return Result<void>::Failure(copied.Error());
    }

    static_cast<StateTreeCompactParameters*>(parameters.Value().Data())->parameters =
        Move(copied.Value());
    compact.copyParameterBindingsOnTick = state.copyParameterBindingsOnTick;
    SetCustomTickRate(stateIndex, state, compact);
    auto parameterTemplate = AddInstanceTemplate(Move(parameters.Value()));
    if (!parameterTemplate) {
        return Result<void>::Failure(parameterTemplate.Error());
    }

    const StateTreeStateHandle self{stateIndex};
    compact.parameterTemplateIndex = parameterTemplate.Value();
    compact.parameterDataHandle = StateTreeDataHandle{
        state.type == StateTreeStateType::Subtree ? StateTreeDataSourceType::SubtreeParameterData
                                                  : StateTreeDataSourceType::StateParameterData,
        build.firstSlot, self};
    uint32 slotCount = 1;

    compact.tasksBegin = static_cast<uint16>(template_->nodes_.Size());
    CompletionTasks completion;
    for (const ObjectHandle handle : state.tasks.View()) {
        if (handle.IsNull()) {
            Log::Warning(LogStateTree, "State Tree ({Asset}) state ({State}) has a missing task",
                         AssetName(), StateLabel(stateIndex).View());
            continue;
        }

        auto opened = Open<StateTreeTask>(handle);
        if (!opened) {
            return Result<void>::Failure(opened.Error());
        }

        const StateTreeTask& task = *opened.Value().object;
        if (completion.count == StateTreeMaxTasksPerGroup) {
            Log::Error(LogStateTree,
                       "State Tree ({Asset}) state ({State}) exceeds the maximum number of tasks "
                       "({Limit})",
                       AssetName(), StateLabel(stateIndex).View(), StateTreeMaxTasksPerGroup);
            Fail(ErrorCode::CapacityExceeded);
            break;
        }

        // 빈 참조가 아닌 task는 instance가 없어도 자리 하나를 차지한다(UE InstanceDataIndex++).
        const StateTreeDataHandle slot{StateTreeDataSourceType::ActiveInstanceData,
                                       static_cast<uint16>(build.firstSlot + slotCount), self};
        nodeRole_ = NodeRole::StateTask;
        nodeState_ = stateIndex;
        auto created = CreateTask(handle, task, slot);
        if (!created) {
            return Result<void>::Failure(created.Error());
        }

        ++slotCount;
        completion.Add(task);
    }

    compact.tasksNum = static_cast<uint8>(template_->nodes_.Size() - compact.tasksBegin);
    compact.enabledTasksNum = completion.enabledCount;
    compact.instanceDataNum = static_cast<uint8>(slotCount);

    const CompletionMask mask =
        MakeCompletionMask(startBit, completion, DiagnosticPlace{stateIndex, ObjectHandle{}});
    compact.completionTasksMask = mask.mask;
    compact.completionTasksMaskBufferIndex = mask.bufferIndex;
    compact.completionTasksMaskBitsOffset = mask.bitsOffset;
    build.completionEndBit = mask.endBit;
    StateTreeCompactFrame& frame = template_->frames_[build.frame];
    if (frame.numberOfTasksStatusMasks < mask.bufferIndex + 1) {
        frame.numberOfTasksStatusMasks = static_cast<uint8>(mask.bufferIndex + 1);
    }

    return Result<void>::Success();
}

Result<StateTreeRuntimeNode*> StateTreeCompiler::CreateTask(ObjectHandle handle,
                                                            const StateTreeTask& task,
                                                            StateTreeDataHandle slot) noexcept {
    auto created = CreateNode(handle, task, StateTreeNodeKind::Task, slot);
    if (created && created.Value() != nullptr) {
        auto* runtime = static_cast<StateTreeRuntimeTask*>(created.Value());
        runtime->taskEnabled_ = task.taskEnabled;
        runtime->transitionHandlingPriority_ = task.transitionHandlingPriority;
    }

    return created;
}

Result<StateTreeRuntimeNode*> StateTreeCompiler::CreateNode(ObjectHandle handle,
                                                            const StateTreeNode& node,
                                                            StateTreeNodeKind kind,
                                                            StateTreeDataHandle slot) noexcept {
    using Created = Result<StateTreeRuntimeNode*>;
    // 노드 번호가 넘치면 이어 갈 번호가 없으므로 바로 멈춘다.
    if (template_->nodes_.Size() >= StateTreeMaxNodes) {
        Log::Error(LogStateTree, "State Tree ({Asset}) has more than {Limit} nodes", AssetName(),
                   StateTreeMaxNodes);
        Fail(ErrorCode::CapacityExceeded);
        return Created::Failure(error_);
    }

    auto type = assets_.AcquireType(access_, handle);
    if (!type) {
        LogBorrowFailure(type.Error());
        return Created::Failure(type.Error());
    }

    // 이름 글자: 에셋 name, 비면 클래스 도구 이름이다.
    NodeText text;
    text.begin = static_cast<uint32>(template_->text_.ByteCount());
    if (!node.name.IsNone()) {
        auto appended = AppendNodeName(node.name, template_->text_);
        if (!appended) {
            return Created::Failure(appended.Error());
        }
    } else {
        const TypeSchema& schema = type.Value().Schema();
        const Span<const char> name = schema.toolName.Size() != 0 ? schema.toolName : schema.name;
        auto appended = template_->text_.TryAppend(StringView(name.Data(), name.Size()));
        if (!appended) {
            return Created::Failure(appended.Error());
        }
    }

    text.size = static_cast<uint32>(template_->text_.ByteCount()) - text.begin;
    const StringView nodeName(template_->text_.Data() + text.begin, text.size);

    // 노드 하나가 두 자리에 놓이면 Error다(UE는 Instanced 복제라 생기지 않는다 — SRD20).
    auto used = usedObjects_.Add(handle);
    if (!used) {
        return Created::Failure(used.Error());
    }

    if (used.Value() == InsertOutcome::AlreadyPresent) {
        Log::Error(LogStateTree, "State Tree ({Asset}) node ({Node}) is used twice", AssetName(),
                   nodeName);
        Fail(ErrorCode::InvalidArgument);
        return Created::Success(nullptr);
    }

    // 스키마가 받지 않는 노드 형식은 만들지 않는다(6.2절 — SRD42).
    if (!schema_.object->IsNodeTypeAllowed(type.Value())) {
        Log::Error(LogStateTree,
                   "State Tree ({Asset}) node ({Node}) type {Type} is not allowed by the schema",
                   AssetName(), nodeName, type.Value().Name());
        Fail(ErrorCode::InvalidArgument);
        return Created::Success(nullptr);
    }

    // 연결 실패는 노드 단위로 판정한다(앞 노드의 실패가 이 노드의 Error가 되지 않는다 — 6.4절).
    const uint32 failuresBefore = linker_.FailureCount();
    linkError_ = ErrorCode::None;
    context_.nodeName_ = nodeName;
    auto made = node.CreateRuntimeNode(context_);
    context_.nodeName_ = StringView();
    // 이어 갈 수 없는 연결 오류면 노드가 무엇을 돌려줬든 바로 멈춘다(6.4절 규칙 1).
    if (linkFatal_ != ErrorCode::None) {
        return Created::Failure(linkFatal_);
    }

    if (!made || made.Value().Get() == nullptr) {
        const ErrorCode code = made ? ErrorCode::InvalidArgument : made.Error();
        Log::Error(LogStateTree, "State Tree ({Asset}) node ({Node}) can't be created: {Error}",
                   AssetName(), nodeName, ErrorCodeName(code));
        Fail(code);
        return Created::Success(nullptr);
    }

    // 실패를 무시하고 실행 노드를 돌려준 노드다(UE UStateTree::Link :836).
    if (linker_.FailureCount() != failuresBefore) {
        Log::Error(LogStateTree,
                   "State Tree ({Asset}) node ({Node}) failed to resolve its references",
                   AssetName(), nodeName);
        Fail(linkError_);
        return Created::Success(nullptr);
    }

    if (made.Value()->Kind() != kind) {
        Log::Error(LogStateTree,
                   "State Tree ({Asset}) node ({Node}) created a runtime node of another kind",
                   AssetName(), nodeName);
        Fail(ErrorCode::InvalidArgument);
        return Created::Success(nullptr);
    }

    StateTreeRuntimeNode* runtime = made.Value().Get();
    const uint16 nodeIndex = static_cast<uint16>(template_->nodes_.Size());
    runtime->nodeIndex_ = nodeIndex;
    runtime->nodeId_ = node.id;
    runtime->nodeType_ = type.Value().Id();
    auto pushedText = nodeTexts_.TryPushBack(text);
    if (!pushedText) {
        return Created::Failure(pushedText.Error());
    }

    // 전환 condition은 자기 전환이 표에 붙은 바로 뒤에 만든다.
    NodeBuild build;
    build.role = nodeRole_;
    build.state = nodeState_;
    if (nodeRole_ == NodeRole::TransitionCondition) {
        build.transition =
            StateTreeIndex16{static_cast<uint16>(template_->transitions_.Size() - 1)};
    }

    auto pushedBuild = nodeBuilds_.TryPushBack(build);
    if (!pushedBuild) {
        return Created::Failure(pushedBuild.Error());
    }

    auto pushedNode = template_->nodes_.TryPushBack(Move(made.Value()));
    if (!pushedNode) {
        static_cast<void>(nodeTexts_.TryPopBack());
        static_cast<void>(nodeBuilds_.TryPopBack());
        return Created::Failure(pushedNode.Error());
    }

    auto pushedId = template_->nodeIds_.TryPushBack(StateTreeTemplate::IdEntry{node.id, nodeIndex});
    if (!pushedId) {
        return Created::Failure(pushedId.Error());
    }

    auto copied = CopyInstanceDefaults(node, *runtime, nodeName, slot);
    if (!copied) {
        return Created::Failure(copied.Error());
    }

    auto runtimeCopied = CopyExecutionRuntimeDefaults(node, *runtime, nodeName);
    if (!runtimeCopied) {
        return Created::Failure(runtimeCopied.Error());
    }

    return Created::Success(runtime);
}

// instance 기본값을 template 표에 복사하고 자리 handle을 준다(3.8절). instance가 없는 노드는
// handle과 기본값 번호가 무효로 남는다.
Result<void> StateTreeCompiler::CopyInstanceDefaults(const StateTreeNode& node,
                                                     StateTreeRuntimeNode& runtime,
                                                     StringView nodeName,
                                                     StateTreeDataHandle slot) noexcept {
    StateTreeInstanceValue value;
    auto copied = CopyDefaults(node.InstanceDefaults(), nodeName, "instance data", value);
    if (!copied || value.IsEmpty()) {
        return copied;
    }

    auto added = AddInstanceTemplate(Move(value));
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    runtime.instanceTemplateIndex_ = added.Value();
    runtime.instanceDataHandle_ = slot;
    return Result<void>::Success();
}

// 실행 runtime data 기본값을 template 표에 복사하고 번호를 준다(10.8절). 노드마다 하나이므로 번호는
// 노드 상한을 넘지 않는다.
Result<void> StateTreeCompiler::CopyExecutionRuntimeDefaults(const StateTreeNode& node,
                                                             StateTreeRuntimeNode& runtime,
                                                             StringView nodeName) noexcept {
    StateTreeInstanceValue value;
    auto copied =
        CopyDefaults(node.ExecutionRuntimeDefaults(), nodeName, "execution runtime data", value);
    if (!copied || value.IsEmpty()) {
        return copied;
    }

    Array<StateTreeInstanceValue>& table = template_->executionRuntimeTemplates_;
    const StateTreeIndex16 index{static_cast<uint16>(table.Size())};
    auto pushed = table.TryPushBack(Move(value));
    if (!pushed) {
        return pushed;
    }

    runtime.executionRuntimeIndex_ = index;
    return Result<void>::Success();
}

Result<void> StateTreeCompiler::CopyDefaults(const StateTreeInstanceDefaults& defaults,
                                             StringView nodeName, StringView dataName,
                                             StateTreeInstanceValue& out) noexcept {
    if (defaults.IsEmpty()) {
        return Result<void>::Success();
    }

    auto type = assets_.Types().AcquireValueType(defaults.type, TypeKind::Struct);
    if (!type) {
        Log::Error(LogStateTree,
                   "State Tree ({Asset}) node ({Node}) {Data} type {Type} can't be acquired "
                   "({Code})",
                   AssetName(), nodeName, dataName, defaults.type, ErrorCodeName(type.Error()));
        Fail(type.Error());
        return Result<void>::Success();
    }

    // 강한 참조·Registry 컨테이너 멤버가 있는 형식은 복사 op가 없다(SRD17).
    if (type.Value().StructOps().copy == nullptr) {
        const TypeSchema& schema = type.Value().Schema();
        Log::Error(
            LogStateTree, "State Tree ({Asset}) node ({Node}) {Data} type {Type} can't be copied",
            AssetName(), nodeName, dataName, StringView(schema.name.Data(), schema.name.Size()));
        Fail(ErrorCode::Unsupported);
        return Result<void>::Success();
    }

    auto value =
        StateTreeInstanceValue::TryMakeCopy(Move(type.Value()), defaults.value, allocator_);
    if (!value) {
        Log::Error(LogStateTree,
                   "State Tree ({Asset}) node ({Node}) {Data} can't be copied ({Code})",
                   AssetName(), nodeName, dataName, ErrorCodeName(value.Error()));
        return Result<void>::Failure(value.Error());
    }

    out = Move(value.Value());
    return Result<void>::Success();
}

Result<StateTreeIndex16>
StateTreeCompiler::AddInstanceTemplate(StateTreeInstanceValue value) noexcept {
    using Added = Result<StateTreeIndex16>;
    Array<StateTreeInstanceValue>& table = template_->instanceTemplates_;
    if (table.Size() >= StateTreeMaxInstanceTemplates) {
        Log::Error(LogStateTree, "State Tree ({Asset}) has more than {Limit} instance defaults",
                   AssetName(), StateTreeMaxInstanceTemplates);
        Fail(ErrorCode::CapacityExceeded);
        return Added::Failure(error_);
    }

    const StateTreeIndex16 index{static_cast<uint16>(table.Size())};
    auto pushed = table.TryPushBack(Move(value));
    if (!pushed) {
        return Added::Failure(pushed.Error());
    }

    return Added::Success(index);
}

} // namespace rocks
