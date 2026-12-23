#include "StateTreeBindingCompiler.h"

#include "StateTreeLog.h"

#include <Base/NumericLimits.h>
#include <Core/Move.h>
#include <Core/Text/EditDistance.h>
#include <Core/Text/StringBuilder.h>
#include <Object/PropertyBag.h>
#include <Object/PropertyBagLayout.h>
#include <Object/PropertyBagLayouts.h>
#include <Object/RuntimeTypeOps.h>
#include <Object/TypeRegistry.h>
#include <Platform/Fatal.h>
#include <StateTree/Runtime/StateTreeRuntimeNode.h>
#include <StateTree/StateTreeCompactParameters.h>
#include <StateTree/StateTreeEvent.generated.h>
#include <StateTree/StateTreeEventSource.h>

// StateTree property binding 컴파일이다(Docs/Design/StateTree 7.4–7.7절). 소스 찾기·접근 규칙·경로
// 풀기·호환은 이 파일, delegate는
// StateTreeBindingDelegates.cpp, 아무 enum 값은 StateTreeBindingAnyEnum.cpp, 호환 표는
// StateTreeCopyRules.cpp다.
namespace rocks {

namespace {

// 복사 표·묶음 번호 상한이다(uint16 범위 — 0xFFFF는 무효 번호, StateTreeCopyBatch는 [begin, end)).
constexpr usize StateTreeMaxCopies = StateTreeIndex16::InvalidValue;
constexpr usize StateTreeMaxCopyBatches = StateTreeIndex16::InvalidValue;

// 공용 단계 pool 상한이다(StateTreeCopyEnd::stepsBegin이 uint16).
constexpr usize StateTreeMaxCopySteps = NumericLimits<uint16>::Max();

// 정렬 키의 멤버 순번 자리다(아래 32 bit는 원소 index + 1).
constexpr uint32 StateTreeSortKeyMemberShift = 32;

// 문맥 자동 binding 후보가 없음이다.
constexpr usize StateTreeNoContext = NumericLimits<usize>::Max();

// 진단에 쓰는 전역 매개변수 소스 이름이다.
constexpr StringView StateTreeGlobalParametersLabel = "global parameters";
// 진단에 쓰는 event 소스 이름의 뒷부분이다.
constexpr StringView StateTreeEventLabelSuffix = " event";

// 두 대상 경로가 같은 자리인지다(InstancedStruct 형식은 보지 않는다 — 같은 멤버다).
bool SameTargetPath(Span<const StateTreeBindingSegment> left,
                    Span<const StateTreeBindingSegment> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index].field != right[index].field ||
            left[index].arrayIndex != right[index].arrayIndex) {
            return false;
        }
    }

    return true;
}

void ClearArrayPromotion(StateTreeCopyEnd& end) noexcept {
    end.elementAddress = nullptr;
    end.elementOps = nullptr;
    end.elementSlotAccess = nullptr;
    end.arrayResize = nullptr;
}

} // namespace

Result<void> StateTreeBindingCompiler::InstancedTypes::InstancedType(PropertyPath prefix,
                                                                     TypeLease& out) noexcept {
    const usize size = prefix.steps.Size();
    if (size == 0 || size > count_ || instanced_[size - 1] == TypeId{}) {
        out = TypeLease();
        return Result<void>::Success();
    }

    auto lease = types_.AcquireValueType(instanced_[size - 1], TypeKind::Struct);
    if (!lease && lease.Error() == ErrorCode::NotFound) {
        // 묶음 struct는 배치 표만 연다.
        lease = types_.PropertyBags().AcquireById(instanced_[size - 1]);
    }

    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    out = Move(lease.Value());
    return Result<void>::Success();
}

StateTreeBindingCompiler::StateTreeBindingCompiler(StateTreeCompiler& compiler) noexcept
    : compiler_(compiler), template_(*compiler.template_), types_(compiler.assets_.Types()),
      allocator_(compiler.allocator_), target_(compiler.allocator_), sortKeys_(compiler.allocator_),
      dispatchers_(compiler.allocator_) {
}

Result<void> StateTreeBindingCompiler::Compile() noexcept {
    const Span<const StateTreePropertyBinding> bindings = compiler_.tree_.object->bindings.View();

    auto checked = CheckExecutionRuntimeData();
    if (!checked) {
        return checked;
    }

    auto reset = ResetDelegates();
    if (!reset) {
        return reset;
    }

    // (대상 순번 << 32 | 에셋 순번)이다 — 정렬하면 노드 번호 순, 그 뒤 상태 매개변수가 상태 번호
    // 순, 그 뒤 전환 번호 순이고 같은 대상 안은 에셋 순이다.
    Array<uint64> targets(allocator_);
    auto reserved = targets.TryReserve(bindings.Size());
    if (!reserved) {
        return reserved;
    }

    for (usize index = 0; index < bindings.Size(); ++index) {
        usize target = 0;
        if (FindTarget(bindings[index].target.structId, target)) {
            static_cast<void>(targets.TryPushBack(
                (static_cast<uint64>(target) << StateTreeSortKeyMemberShift) | index));
        }
    }

    targets.Sort([](uint64 left, uint64 right) noexcept { return left < right; });

    Array<uint32> targetBindings(allocator_);
    usize at = 0;
    const usize transitionBase = template_.nodes_.Size() + template_.states_.Size();
    const usize targetCount = transitionBase + template_.transitions_.Size();
    for (usize target = 0; target < targetCount; ++target) {
        targetBindings.Clear();
        while (at < targets.Size() && (targets[at] >> StateTreeSortKeyMemberShift) == target) {
            auto pushed = targetBindings.TryPushBack(static_cast<uint32>(targets[at]));
            if (!pushed) {
                return pushed;
            }

            ++at;
        }

        if (target >= transitionBase) {
            auto compiled = CompileTransition(static_cast<uint16>(target - transitionBase),
                                              targetBindings.View());
            if (!compiled) {
                return compiled;
            }

            continue;
        }

        if (!OpenTarget(target)) {
            continue;
        }

        auto compiled = CompileTarget(targetBindings.View());
        if (!compiled) {
            return compiled;
        }
    }

    return compiler_.EndStage();
}

StateTreeBindingCompiler::BindingInput
StateTreeBindingCompiler::InputOf(const StateTreePropertyBinding& binding) noexcept {
    return BindingInput{binding.source.structId, binding.source.segments.View(),
                        binding.target.segments.View(), binding.completion};
}

bool StateTreeBindingCompiler::FindTarget(const Guid& id, usize& target) noexcept {
    // 노드가 되지 않은 함수(쓰이지 않음)는 컴파일이 이미 알렸다.
    const StateTreeIndex16 node = template_.FindNode(id);
    if (!node.IsValid() && compiler_.FindFunction(id) != nullptr) {
        return false;
    }

    if (node.IsValid()) {
        if (!template_.nodes_[node.value]->instanceDataHandle_.IsValid()) {
            Log::Error(LogStateTree, "State Tree ({Asset}) binding target ({Id}) has no data",
                       compiler_.AssetName(), id);
            compiler_.Fail(ErrorCode::InvalidArgument);
            return false;
        }

        target = node.value;
        return true;
    }

    const StateTreeTemplate::IdEntry* parameters = compiler_.FindParameters(id);
    if (parameters == nullptr) {
        const StateTreeIndex16 transition = template_.FindTransition(id);
        if (transition.IsValid()) {
            target = template_.nodes_.Size() + template_.states_.Size() + transition.value;
            return true;
        }

        Log::Error(LogStateTree, "State Tree ({Asset}) binding target ({Id}) not found",
                   compiler_.AssetName(), id);
        compiler_.Fail(ErrorCode::NotFound);
        return false;
    }

    // 전역 매개변수는 소스일 뿐이다(값은 에셋 기본값·Start 인자·SetGlobalParameters가 준다).
    if (parameters->index == StateTreeCompiler::NoEditorParent) {
        Log::Error(LogStateTree,
                   "State Tree ({Asset}) binding target ({Id}) is the global parameters, which can "
                   "not be bound",
                   compiler_.AssetName(), id);
        compiler_.Fail(ErrorCode::InvalidArgument);
        return false;
    }

    if (template_.states_[parameters->index].type == StateTreeStateType::Subtree) {
        Log::Error(LogStateTree,
                   "State Tree ({Asset}) state ({State}) parameters: subtree parameters can't be "
                   "bound, the linked state provides them",
                   compiler_.AssetName(), compiler_.StateLabel(parameters->index).View());
        compiler_.Fail(ErrorCode::InvalidArgument);
        return false;
    }

    if (StateParameters(parameters->index).IsEmpty()) {
        Log::Error(LogStateTree, "State Tree ({Asset}) binding target ({Id}) has no data",
                   compiler_.AssetName(), id);
        compiler_.Fail(ErrorCode::InvalidArgument);
        return false;
    }

    target = template_.nodes_.Size() + parameters->index;
    return true;
}

bool StateTreeBindingCompiler::OpenTarget(usize index) noexcept {
    target_ = Target(allocator_);
    if (index < template_.nodes_.Size()) {
        const StateTreeRuntimeNode& node = *template_.nodes_[index];
        if (!node.instanceDataHandle_.IsValid()) {
            return false;
        }

        const StateTreeInstanceValue& instance =
            template_.instanceTemplates_[node.instanceTemplateIndex_.value];
        target_.node = static_cast<uint16>(index);
        const StateTreeCompiler::NodeBuild& build = compiler_.nodeBuilds_[index];
        target_.id = node.nodeId_;
        target_.scopeNode = build.role == StateTreeCompiler::NodeRole::PropertyFunction
                                ? build.rootNode.value
                                : target_.node;
        target_.state = build.state;
        target_.type = &instance.Type();
        target_.value = instance.Data();
        auto label = TryFormat(allocator_, "node ({})", NodeName(target_.node));
        target_.label = label ? Move(label.Value()) : String(allocator_);
        return true;
    }

    const uint16 state = static_cast<uint16>(index - template_.nodes_.Size());
    const PropertyBag& parameters = StateParameters(state);
    if (parameters.IsEmpty()) {
        return false;
    }

    target_.id = compiler_.stateBuilds_[state].source.object->parametersId;
    target_.state = state;
    target_.type = &parameters.StructType();
    target_.value = parameters.Data();
    auto label = TryFormat(allocator_, "state ({}) parameters", compiler_.StateLabel(state).View());
    target_.label = label ? Move(label.Value()) : String(allocator_);
    return true;
}

const PropertyBag& StateTreeBindingCompiler::StateParameters(uint16 state) const noexcept {
    const StateTreeInstanceValue& value =
        template_.instanceTemplates_[template_.states_[state].parameterTemplateIndex.value];
    return static_cast<const StateTreeCompactParameters*>(value.Data())->parameters;
}

Result<void> StateTreeBindingCompiler::CompileTarget(Span<const uint32> bindings) noexcept {
    const Span<const StateTreePropertyBinding> all = compiler_.tree_.object->bindings.View();
    Array<PendingCopy> inputs(allocator_);
    Array<PendingCopy> outputs(allocator_);
    sortKeys_.Clear();
    for (usize at = 0; at < bindings.Size(); ++at) {
        const StateTreePropertyBinding& binding = all[bindings[at]];
        // 같은 대상 경로가 둘이면 Error다(앞의 것만 푼다 — UE AddBinding은 앞의 것을 바꾼다).
        bool duplicate = false;
        for (usize before = 0; before < at && !duplicate; ++before) {
            duplicate = SameTargetPath(all[bindings[before]].target.segments.View(),
                                       binding.target.segments.View());
        }

        if (duplicate) {
            Side target;
            String path(allocator_);
            auto cloned = target_.type->Clone();
            if (cloned) {
                target.root = Move(cloned.Value());
                if (ConvertPath(binding.target.segments.View(), target_.value, target)) {
                    path = PathText(target);
                }
            }

            Log::Error(LogStateTree,
                       "State Tree ({Asset}) {Owner}: property {Path} is bound "
                       "twice",
                       compiler_.AssetName(), target_.label.View(), path.View());
            compiler_.Fail(ErrorCode::InvalidArgument);
            continue;
        }

        auto compiled = CompileBinding(InputOf(binding), inputs, outputs);
        if (!compiled) {
            return compiled;
        }
    }

    // 묶음 멤버에는 용도 플래그가 없다(출력도 없다 — 8.2절).
    if (target_.IsParameters()) {
        auto checked = CheckParameterReferences(bindings);
        if (!checked) {
            return checked;
        }

        const StateTreeCompiler::StateBuild& build = compiler_.stateBuilds_[target_.state];
        StateTreeCopyBatch functions;
        functions.functionsBegin = build.functionsBegin;
        functions.functionsEnd = build.functionsEnd;
        functions.functionState = StateTreeStateHandle{target_.state};
        return AppendBatch(inputs, functions,
                           template_.states_[target_.state].parameterBindingsBatch);
    }

    auto checked = CheckUsage(*target_.type, bindings, inputs, outputs);
    if (!checked) {
        return checked;
    }

    StateTreeRuntimeNode& node = *template_.nodes_[target_.node];
    const StateTreeCompiler::NodeBuild& build = compiler_.nodeBuilds_[target_.node];
    StateTreeCopyBatch functions;
    functions.functionsBegin = build.functionsBegin;
    functions.functionsEnd = build.functionsEnd;
    functions.functionState = StateTreeStateHandle{build.state};
    auto appendedInputs = AppendBatch(inputs, functions, node.bindingsBatch_);
    if (!appendedInputs) {
        return appendedInputs;
    }

    return AppendBatch(outputs, StateTreeCopyBatch{}, node.outputBindingsBatch_);
}

Result<void> StateTreeBindingCompiler::CompileBinding(const BindingInput& binding,
                                                      Array<PendingCopy>& inputs,
                                                      Array<PendingCopy>& outputs) noexcept {
    // 1. 대상 경로(빈 경로는 받지 않는다 — UE도 같은 뜻의 Error).
    if (binding.targetSegments.IsEmpty()) {
        Log::Error(LogStateTree,
                   "State Tree ({Asset}) {Owner}: target struct can not be bound directly",
                   compiler_.AssetName(), target_.label.View());
        compiler_.Fail(ErrorCode::InvalidArgument);
        return Result<void>::Success();
    }

    Side target;
    auto targetType = target_.type->Clone();
    if (!targetType) {
        return Result<void>::Failure(targetType.Error());
    }

    target.root = Move(targetType.Value());
    if (!ConvertPath(binding.targetSegments, target_.value, target)) {
        return Result<void>::Success();
    }

    auto targetResolved = ResolveSide(target);
    if (!targetResolved) {
        return Result<void>::Failure(targetResolved.Error());
    }

    if (!targetResolved.Value()) {
        return Result<void>::Success();
    }

    // 대상이 listener면 복사가 아니라 dispatcher를 잇는다(9.12절).
    if (IsListener(target.location) ||
        binding.completion != StateTreeTaskCompletionCondition::None) {
        return CompileListener(binding, target);
    }

    // 2. 소스: 찾기 → 접근 규칙 → 경로(7.5절).
    Side source;
    Source info(allocator_);
    auto opened = OpenSource(binding, source, info);
    if (!opened) {
        return Result<void>::Failure(opened.Error());
    }

    if (!opened.Value()) {
        return Result<void>::Success();
    }

    if (!IsVisible(info)) {
        ReportNotVisible(PathText(target).View(), info.name.View());
        return Result<void>::Success();
    }

    WarnOwnStateSource(info);
    if (source.object && !binding.sourceSegments.IsEmpty()) {
        Log::Error(LogStateTree,
                   "State Tree ({Asset}) {Owner}: binding into object members is not "
                   "supported yet ({Source})",
                   compiler_.AssetName(), target_.label.View(), info.name.View());
        compiler_.Fail(ErrorCode::Unsupported);
        return Result<void>::Success();
    }

    if (!source.object) {
        if (!ConvertPath(binding.sourceSegments, info.value, source)) {
            return Result<void>::Success();
        }

        auto sourceResolved = ResolveSide(source);
        if (!sourceResolved) {
            return Result<void>::Failure(sourceResolved.Error());
        }

        if (!sourceResolved.Value()) {
            return Result<void>::Success();
        }

        if (info.IsEvent()) {
            auto known = CheckEventPayload(source, info);
            if (!known) {
                return Result<void>::Failure(known.Error());
            }

            if (!known.Value()) {
                return Result<void>::Success();
            }
        }
    }

    // delegate의 번호는 복사하거나 참조하지 않는다. 그것을 담은 struct도 같다(9.12절).
    auto targetHolds = HoldsDelegate(target);
    if (!targetHolds) {
        return Result<void>::Failure(targetHolds.Error());
    }

    if (targetHolds.Value()) {
        ReportDelegateCopy(PathText(target).View());
        return Result<void>::Success();
    }

    if (!source.object) {
        auto sourceHolds = HoldsDelegate(source);
        if (!sourceHolds) {
            return Result<void>::Failure(sourceHolds.Error());
        }

        if (sourceHolds.Value()) {
            ReportDelegateCopy(SideText(info.name.View(), source).View());
            return Result<void>::Success();
        }
    }

    // 함수의 결과는 복사하는 동안만 산다. 가리키거나 쓸 자리가 아니다(10.7절).
    const bool output = HasFlag(target.location.RootFieldFlags(), FieldFlags::BindOutput);
    if (IsFunctionResult(info) && (output || IsReference(target.location))) {
        Log::Error(LogStateTree,
                   "State Tree ({Asset}) {Owner}: property function ({Function}) can only be bound "
                   "to a copied input",
                   compiler_.AssetName(), target_.label.View(), info.name.View());
        compiler_.Fail(ErrorCode::InvalidArgument);
        return Result<void>::Success();
    }

    // 대상이 property ref면 복사가 아니라 참조다(8.7절).
    if (IsReference(target.location)) {
        return CompileReference(target, source, info);
    }

    // 전역 매개변수에 든 ref의 번호는 부른 에셋의 것이다. 복사하면 이 에셋의 번호로 읽힌다(SRD93).
    if (info.kind == SourceKind::GlobalParameters && !IsReference(source.location)) {
        auto held = HoldsReference(source);
        if (!held) {
            return Result<void>::Failure(held.Error());
        }

        if (held.Value()) {
            Log::Error(LogStateTree,
                       "State Tree ({Asset}) {Owner}: global parameter {Source} holds a property "
                       "reference and can't be copied",
                       compiler_.AssetName(), target_.label.View(),
                       SideText(info.name.View(), source).View());
            compiler_.Fail(ErrorCode::Unsupported);
            return Result<void>::Success();
        }
    }

    // 3. 출력 binding(대상 첫 멤버 BindOutput — 7.6절 3).
    if (output && IsEvaluationTarget()) {
        Log::Error(LogStateTree,
                   "State Tree ({Asset}) {Owner}: output binding on {Kind} is not supported",
                   compiler_.AssetName(), target_.label.View(), EvaluationKindName());
        compiler_.Fail(ErrorCode::Unsupported);
        return Result<void>::Success();
    }

    const String sourceText = SideText(info.name.View(), source);
    if (output && source.object) {
        const String targetText = PathText(target);
        Log::Error(LogStateTree,
                   "State Tree ({Asset}) {Owner}: output property {Target} cannot be bound "
                   "to object {Source}",
                   compiler_.AssetName(), target_.label.View(), targetText.View(),
                   sourceText.View());
        compiler_.Fail(ErrorCode::InvalidArgument);
        return Result<void>::Success();
    }

    // event는 보낸 뒤 바뀌지 않는다(SRD63).
    if (output && info.IsEvent()) {
        Log::Error(LogStateTree,
                   "State Tree ({Asset}) {Owner}: output binding can not write to event {Source}",
                   compiler_.AssetName(), target_.label.View(), sourceText.View());
        compiler_.Fail(ErrorCode::InvalidArgument);
        return Result<void>::Success();
    }

    // 참조가 가리키는 자리는 컴파일이 정하므로 출력으로 덮을 수 없다(UE :2997).
    if (output && IsReference(source.location)) {
        Log::Error(LogStateTree,
                   "State Tree ({Asset}) {Owner}: output binding can not write to property "
                   "reference {Source}",
                   compiler_.AssetName(), target_.label.View(), sourceText.View());
        compiler_.Fail(ErrorCode::InvalidArgument);
        return Result<void>::Success();
    }

    // 4. 호환과 복사 종류(7.7절 — 출력은 뒤집은 쌍).
    StateTreeCopyRules::Decision decision;
    if (source.object) {
        const ValueKind kind = target.location.IsBit() ? ValueKind::Bool : target.location.Kind();
        if (kind == ValueKind::SoftObjectReference) {
            const String targetText = PathText(target);
            Log::Error(LogStateTree,
                       "State Tree ({Asset}) {Owner}: binding object {Source} to the soft "
                       "reference {Target} is not supported yet",
                       compiler_.AssetName(), target_.label.View(), sourceText.View(),
                       targetText.View());
            compiler_.Fail(ErrorCode::Unsupported);
            return Result<void>::Success();
        }

        if (kind == ValueKind::WeakObjectReference &&
            StateTreeCopyRules::ReferenceDerives(types_, source.root.Id(),
                                                 target.location.TargetType())) {
            decision.compatible = true;
            decision.kind = StateTreeCopyKind::ObjectHandle;
        }
    } else if (!output && IsAnyEnum(target.location) && !source.location.IsWholeValue() &&
               source.location.Kind() == ValueKind::Enum) {
        auto anyEnum = OpenAnyEnum(binding, source, sourceText.View(), target, decision);
        if (!anyEnum) {
            return Result<void>::Failure(anyEnum.Error());
        }

        if (!anyEnum.Value()) {
            return Result<void>::Success();
        }
    } else {
        const StateTreeCopyRules::EndType sourceEnd =
            StateTreeCopyRules::EndTypeOf(types_, source.location);
        const StateTreeCopyRules::EndType targetEnd =
            StateTreeCopyRules::EndTypeOf(types_, target.location);
        decision = output ? StateTreeCopyRules::Decide(types_, targetEnd, sourceEnd)
                          : StateTreeCopyRules::Decide(types_, sourceEnd, targetEnd);
    }

    if (!decision.compatible) {
        const String targetText = PathText(target);
        Log::Error(LogStateTree,
                   "State Tree ({Asset}) {Owner}: cannot copy properties between {Source} "
                   "and {Target}, properties are incompatible",
                   compiler_.AssetName(), target_.label.View(), sourceText.View(),
                   targetText.View());
        compiler_.Fail(ErrorCode::TypeMismatch);
        return Result<void>::Success();
    }

    // 5. 값 연산 copy를 쓰는 복사는 두 끝 값 모두 복사할 수 있어야 한다(쓰기 barrier 우회 금지).
    const Side& to = output ? source : target;
    const Side& from = output ? target : source;
    const bool needsCopy =
        decision.kind == StateTreeCopyKind::Struct || decision.kind == StateTreeCopyKind::Complex;
    const Side* uncopyable = nullptr;
    if (needsCopy) {
        if (!source.location.CanCopy()) {
            uncopyable = &source;
        } else if (!target.location.CanCopy()) {
            uncopyable = &target;
        }
    } else if (decision.kind == StateTreeCopyKind::PromoteArray) {
        // 길이를 맞추고 원소를 읽고 쓴다 — 참조 원소는 원소 값 연산 copy를 쓴다.
        const bool referenceElements = decision.promoteFrom == ValueKind::Opaque;
        if (from.location.ElementAddress() == nullptr) {
            uncopyable = &from;
        } else if (to.location.ElementAddress() == nullptr ||
                   to.location.ArrayResize() == nullptr ||
                   (referenceElements && to.location.ElementSlotAccess() == nullptr &&
                    (to.location.ElementOps() == nullptr ||
                     to.location.ElementOps()->copy == nullptr))) {
            uncopyable = &to;
        }
    }

    if (uncopyable != nullptr) {
        const String text =
            uncopyable == &source ? SideText(info.name.View(), source) : PathText(target);
        Log::Error(LogStateTree,
                   "State Tree ({Asset}) {Owner}: property {Path} can't be "
                   "copied",
                   compiler_.AssetName(), target_.label.View(), text.View());
        compiler_.Fail(ErrorCode::Unsupported);
        return Result<void>::Success();
    }

    // 6. 복사를 만든다(정렬 키는 lease를 옮기기 전에 — InstancedStruct 단계 형식을 쓴다).
    PendingCopy pending;
    pending.copy.sourceHandle = info.handle;
    pending.copy.sourceType = source.root.Id();
    pending.copy.kind = decision.kind;
    pending.copy.promoteFrom = decision.promoteFrom;
    pending.copy.promoteTo = decision.promoteTo;
    pending.copy.output = output;
    pending.order = nextOrder_++;
    auto keyed = AppendSortKeys(target, pending);
    if (!keyed) {
        return keyed;
    }

    auto sourceAppended = AppendEnd(source, pending.copy.source);
    if (!sourceAppended) {
        return Result<void>::Failure(sourceAppended.Error());
    }

    if (!sourceAppended.Value()) {
        return Result<void>::Success();
    }

    auto targetAppended = AppendEnd(target, pending.copy.target);
    if (!targetAppended) {
        return Result<void>::Failure(targetAppended.Error());
    }

    if (!targetAppended.Value()) {
        return Result<void>::Success();
    }

    // 배열 승격 칸은 PromoteArray만 쓴다(그 밖은 비운다 — 7.7절). 길이 함수는 복사 방향의 대상
    // 배열 것만 남긴다.
    if (decision.kind != StateTreeCopyKind::PromoteArray) {
        ClearArrayPromotion(pending.copy.source);
        ClearArrayPromotion(pending.copy.target);
    } else {
        (output ? pending.copy.target : pending.copy.source).arrayResize = nullptr;
    }

    // 상자 복사 함수는 BagContainer의 복사 방향 대상 것만 남긴다.
    (output ? pending.copy.target : pending.copy.source).erasedCopy = nullptr;
    if (decision.kind != StateTreeCopyKind::BagContainer) {
        (output ? pending.copy.source : pending.copy.target).erasedCopy = nullptr;
    }

    return (output ? outputs : inputs).TryPushBack(pending);
}

Result<bool> StateTreeBindingCompiler::OpenSource(const BindingInput& binding, Side& side,
                                                  Source& source) noexcept {
    using Opened = Result<bool>;
    const Span<const StateTreeDataDesc> descs = template_.contextDataDescs_.View();
    for (usize index = 0; index < descs.Size(); ++index) {
        const StateTreeDataDesc& desc = descs[index];
        if (desc.id != binding.sourceId) {
            continue;
        }

        auto type = compiler_.AcquireDataType(desc.type);
        if (!type) {
            if (type.Error() == ErrorCode::OutOfMemory) {
                return Opened::Failure(type.Error());
            }

            // 0단계가 연 형식이라 보통 닿지 않는다(그 사이 등록이 바뀐 경우).
            Log::Error(LogStateTree,
                       "State Tree ({Asset}) {Owner}: binding source ({Id}) type can't be "
                       "acquired ({Code})",
                       compiler_.AssetName(), target_.label.View(), binding.sourceId,
                       ErrorCodeName(type.Error()));
            compiler_.Fail(type.Error());
            return Opened::Success(false);
        }

        side.root = Move(type.Value());
        side.object = desc.kind != TypeKind::Struct;
        source.handle = desc.handle;
        static_cast<void>(
            source.name.TryAssign(compiler_.ContextDataNameView(static_cast<uint16>(index))));
        return Opened::Success(true);
    }

    if (const StateTreeTemplate::IdEntry* parameters = compiler_.FindParameters(binding.sourceId)) {
        return OpenParameterSource(parameters->index, binding, side, source);
    }

    bool event = false;
    auto openedEvent = OpenEventSource(binding.sourceId, side, source, event);
    if (!openedEvent) {
        return Opened::Failure(openedEvent.Error());
    }

    if (event) {
        return Opened::Success(true);
    }

    const StateTreeIndex16 node = template_.FindNode(binding.sourceId);
    if (!node.IsValid()) {
        Log::Error(LogStateTree,
                   "State Tree ({Asset}) {Owner}: could not find binding source ({Id})",
                   compiler_.AssetName(), target_.label.View(), binding.sourceId);
        compiler_.Fail(ErrorCode::NotFound);
        return Opened::Success(false);
    }

    const StateTreeRuntimeNode& runtime = *template_.nodes_[node.value];
    if (!runtime.instanceDataHandle_.IsValid()) {
        Log::Error(LogStateTree, "State Tree ({Asset}) {Owner}: binding source ({Id}) has no data",
                   compiler_.AssetName(), target_.label.View(), binding.sourceId);
        compiler_.Fail(ErrorCode::InvalidArgument);
        return Opened::Success(false);
    }

    const StateTreeInstanceValue& instance =
        template_.instanceTemplates_[runtime.instanceTemplateIndex_.value];
    auto type = instance.Type().Clone();
    if (!type) {
        return Opened::Failure(type.Error());
    }

    side.root = Move(type.Value());
    source.kind = SourceKind::Node;
    source.handle = runtime.instanceDataHandle_;
    source.index = node.value;
    source.value = instance.Data();
    static_cast<void>(source.name.TryAssign(NodeName(node.value)));
    return Opened::Success(true);
}

Result<bool> StateTreeBindingCompiler::OpenParameterSource(uint16 state,
                                                           const BindingInput& binding, Side& side,
                                                           Source& source) noexcept {
    using Opened = Result<bool>;
    const bool global = state == StateTreeCompiler::NoEditorParent;
    const PropertyBag& parameters = global ? template_.defaultParameters_ : StateParameters(state);
    if (parameters.IsEmpty()) {
        Log::Error(LogStateTree, "State Tree ({Asset}) {Owner}: binding source ({Id}) has no data",
                   compiler_.AssetName(), target_.label.View(), binding.sourceId);
        compiler_.Fail(ErrorCode::InvalidArgument);
        return Opened::Success(false);
    }

    auto type = parameters.StructType().Clone();
    if (!type) {
        return Opened::Failure(type.Error());
    }

    side.root = Move(type.Value());
    source.kind = global ? SourceKind::GlobalParameters : SourceKind::StateParameters;
    source.handle = global ? StateTreeDataHandle{StateTreeDataSourceType::GlobalParameterData, 0,
                                                 StateTreeStateHandle{}}
                           : template_.states_[state].parameterDataHandle;
    source.index = state;
    source.value = parameters.Data();
    if (global) {
        static_cast<void>(source.name.TryAssign(StateTreeGlobalParametersLabel));
    } else {
        auto name = TryFormat(allocator_, "{} parameters", compiler_.StateLabel(state).View());
        if (name) {
            source.name = Move(name.Value());
        }
    }

    return Opened::Success(true);
}

Result<void> StateTreeBindingCompiler::OpenEventSource(const Guid& sourceId, Side& side,
                                                       Source& source, bool& found) noexcept {
    // 소스 id는 owner id에 상수를 XOR한 값이라 한 번 더 하면 owner id다.
    const Guid owner = StateTreeEventSourceId(sourceId);
    const StateTreeStateHandle state = template_.FindState(owner);
    const StateTreeIndex16 transition = template_.FindTransition(owner);
    String name(allocator_);
    if (state.IsValid() && template_.states_[state.index].hasRequiredEvent) {
        source.kind = SourceKind::StateEvent;
        source.index = state.index;
        source.handle = StateTreeDataHandle{StateTreeDataSourceType::StateEventData, 0, state};
        name = compiler_.StateLabel(state.index);
    } else if (transition.IsValid() && template_.transitions_[transition.value].trigger ==
                                           StateTreeTransitionTrigger::OnEvent) {
        source.kind = SourceKind::TransitionEvent;
        source.index = transition.value;
        source.handle = StateTreeDataHandle{StateTreeDataSourceType::TransitionEventData,
                                            transition.value, StateTreeStateHandle::Invalid()};
        name = compiler_.TransitionLabel(transition.value);
    } else {
        found = false;
        return Result<void>::Success();
    }

    auto type = types_.AcquireValueType(GeneratedType<StateTreeEvent>::Id(), TypeKind::Struct);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    side.root = Move(type.Value());
    static_cast<void>(name.TryAppend(StateTreeEventLabelSuffix));
    source.name = Move(name);
    found = true;
    return Result<void>::Success();
}

Result<bool> StateTreeBindingCompiler::CheckEventPayload(Side& side,
                                                         const Source& source) noexcept {
    using Checked = Result<bool>;
    const Span<TypeLease> contents = side.location.InstancedLeases();
    if (contents.IsEmpty()) {
        return Checked::Success(true);
    }

    // event의 InstancedStruct 멤버는 payload뿐이라 첫 담긴 형식이 payload의 것이다.
    const StateTreeCompactEventDesc& desc =
        source.kind == SourceKind::StateEvent ? template_.states_[source.index].requiredEventToEnter
                                              : template_.transitions_[source.index].requiredEvent;
    if (desc.payloadType != TypeId{}) {
        auto known = types_.AcquireValueType(desc.payloadType, TypeKind::Struct);
        if (!known) {
            return Checked::Failure(known.Error());
        }

        if (known.Value().IsA(contents[0].Id())) {
            return Checked::Success(true);
        }
    }

    Log::Error(LogStateTree,
               "State Tree ({Asset}) {Owner}: event payload of {Source} is not known to be {Type}",
               compiler_.AssetName(), target_.label.View(), source.name.View(), contents[0].Name());
    compiler_.Fail(ErrorCode::TypeMismatch);
    return Checked::Success(false);
}

bool StateTreeBindingCompiler::ConvertPath(Span<const StateTreeBindingSegment> segments,
                                           const void* value, Side& side) noexcept {
    if (segments.Size() > MaxPropertyPathSteps) {
        Log::Error(LogStateTree,
                   "State Tree ({Asset}) {Owner}: failed to resolve binding path of {Count} "
                   "segments: {Reason}",
                   compiler_.AssetName(), target_.label.View(), segments.Size(),
                   PropertyPathErrorName(PropertyPathError::TooDeep));
        compiler_.Fail(ErrorCode::InvalidArgument);
        return false;
    }

    side.stepCount = segments.Size();
    for (usize index = 0; index < segments.Size(); ++index) {
        const StateTreeBindingSegment& segment = segments[index];
        if (segment.arrayIndex == StateTreeBindingNoIndex) {
            side.steps[index] = PathStep{segment.field};
        } else if (segment.arrayIndex >= 0) {
            side.steps[index] = PathStep{segment.field, static_cast<uint32>(segment.arrayIndex),
                                         PathSelector::Index};
        } else {
            Log::Error(LogStateTree,
                       "State Tree ({Asset}) {Owner}: failed to resolve binding path: "
                       "array index {Index} is negative",
                       compiler_.AssetName(), target_.label.View(), segment.arrayIndex);
            compiler_.Fail(ErrorCode::InvalidArgument);
            return false;
        }

        side.instanced[index] = segment.instancedType;
    }

    return value == nullptr || FillInstancedFromValue(side, value);
}

// 노드 instance 기본값을 경로대로 따라가 InstancedStruct·PropertyBag에 지금 담긴 형식을 쓴다(UE
// UpdateSegmentsFromValue — 저장된 형식은 쓰지 않는다). 따라갈 수 없으면 그 단계 형식을 비워 둔다
// (풀기가 InstancedEmpty 등으로 알린다).
bool StateTreeBindingCompiler::FillInstancedFromValue(Side& side, const void* value) noexcept {
    for (usize index = 0; index < side.stepCount; ++index) {
        side.instanced[index] = TypeId{};
    }

    for (usize index = 0; index + 1 < side.stepCount; ++index) {
        ValueLocation prefix;
        const PropertyPath path{Span<const PathStep>(side.steps, index + 1)};
        auto resolved = ResolveValueLocation(types_, side.root, path,
                                             Span<const TypeId>(side.instanced, index + 1), prefix);
        if (!resolved) {
            return true;
        }

        const bool bag = prefix.Kind() == ValueKind::PropertyBag;
        if (!bag &&
            (prefix.Kind() != ValueKind::InstancedStruct || prefix.InstancedContent() == nullptr)) {
            continue;
        }

        // 읽기만 한다(값 자리 단계는 쓰기 가능한 주소를 받는다).
        void* at = ResolveValueSteps(prefix.Steps(), const_cast<void*>(value));
        if (at == nullptr) {
            return true;
        }

        if (bag) {
            const PropertyBag& content = *static_cast<const PropertyBag*>(at);
            if (content.IsEmpty()) {
                continue;
            }

            side.instanced[index] = content.StructType().Id();

            // 경로는 id로 지금 배치를 연다. 멤버 형식이 바뀌기 전의 값이면 자리가 어긋난다.
            auto current = types_.PropertyBags().AcquireById(side.instanced[index]);
            if (!current || PropertyBagLayoutOf(current.Value()) != content.Layout()) {
                const String text = PathText(side);
                Log::Error(LogStateTree,
                           "State Tree ({Asset}) {Owner}: property bag in binding path {Path} has "
                           "an outdated layout",
                           compiler_.AssetName(), target_.label.View(), text.View());
                compiler_.Fail(ErrorCode::TypeMismatch);
                return false;
            }

            continue;
        }

        const TypeLease* type = nullptr;
        if (prefix.InstancedContent()(at, type) != nullptr && type != nullptr) {
            side.instanced[index] = type->Id();
        }
    }

    return true;
}

Result<bool> StateTreeBindingCompiler::ResolveSide(Side& side) noexcept {
    PropertyPathFailure failure;
    const PropertyPath path{Span<const PathStep>(side.steps, side.stepCount)};
    auto resolved = ResolveValueLocation(types_, side.root, path,
                                         Span<const TypeId>(side.instanced, side.stepCount),
                                         side.location, &failure);
    if (resolved) {
        return Result<bool>::Success(true);
    }

    if (resolved.Error() == ErrorCode::OutOfMemory) {
        return Result<bool>::Failure(resolved.Error());
    }

    const String text = PathText(side);
    Log::Error(LogStateTree,
               "State Tree ({Asset}) {Owner}: failed to resolve binding path {Path}: "
               "{Reason}",
               compiler_.AssetName(), target_.label.View(), text.View(),
               PropertyPathErrorName(failure.reason));
    compiler_.Fail(resolved.Error());
    return Result<bool>::Success(false);
}

Result<void> StateTreeBindingCompiler::CheckUsage(const TypeLease& instanceType,
                                                  Span<const uint32> bindings,
                                                  Array<PendingCopy>& inputs,
                                                  Array<PendingCopy>& outputs) noexcept {
    const TypeSchema& schema = instanceType.Schema();
    for (const FieldSchema& field : schema.fields) {
        const bool input = HasFlag(field.flags, FieldFlags::BindInput) &&
                           !HasFlag(field.flags, FieldFlags::BindOptional);
        const bool context = HasFlag(field.flags, FieldFlags::BindContext);
        const bool reference = IsReferenceField(field);
        // 묶인 listener의 용도는 CompileListener가 본다.
        const bool listener =
            IsListenerField(field) && (context || HasFlag(field.flags, FieldFlags::BindOutput));
        if (!listener && !input && !context && !reference) {
            continue;
        }

        // 그 멤버를 첫 세그먼트로 하는 binding이 있으면 묶였다(풀기에 실패했어도 — 오류는 한 번).
        const bool bound = IsFieldBound(bindings, field.id);
        if (reference) {
            auto checked = CheckReferenceField(instanceType, field, bound, true);
            if (!checked) {
                return checked;
            }

            continue;
        }

        if (bound) {
            continue;
        }

        if (listener) {
            ReportListenerUsage(FieldName(field));
            continue;
        }

        if (input) {
            Log::Error(LogStateTree,
                       "State Tree ({Asset}): input property '{Property}' on {Node} is expected to "
                       "have a binding",
                       compiler_.AssetName(), FieldName(field), NodeName(target_.node));
            compiler_.Fail(ErrorCode::InvalidArgument);
            continue;
        }

        auto contextBound = BindContext(field, inputs, outputs);
        if (!contextBound) {
            return contextBound;
        }
    }

    return Result<void>::Success();
}

bool StateTreeBindingCompiler::IsFieldBound(Span<const uint32> bindings,
                                            const Guid& field) const noexcept {
    const Span<const StateTreePropertyBinding> all = compiler_.tree_.object->bindings.View();
    for (const uint32 binding : bindings) {
        const Span<const StateTreeBindingSegment> segments = all[binding].target.segments.View();
        if (!segments.IsEmpty() && segments[0].field == field) {
            return true;
        }
    }

    return false;
}

// binding이 없는 Context 멤버를 형식·이름이 맞는 문맥 data 통째에 묶는다(UE FindContextData).
Result<void> StateTreeBindingCompiler::BindContext(const FieldSchema& field,
                                                   Array<PendingCopy>& inputs,
                                                   Array<PendingCopy>& outputs) noexcept {
    const ValueKind kind = field.value.kind;
    const StringView property = FieldName(field);
    if (kind != ValueKind::Struct && kind != ValueKind::WeakObjectReference) {
        Log::Error(LogStateTree,
                   "State Tree ({Asset}): the type of context property '{Property}' on {Node} is "
                   "expected to be object reference or struct",
                   compiler_.AssetName(), property, NodeName(target_.node));
        compiler_.Fail(ErrorCode::InvalidArgument);
        return Result<void>::Success();
    }

    // 점수 = 1 − 거리 / 길이 합이다. 교차 곱 정수 비교로 가장 높은 앞의 것을 고른다.
    const Span<const StateTreeDataDesc> descs = template_.contextDataDescs_.View();
    usize best = StateTreeNoContext;
    usize bestDistance = 0;
    usize bestSum = 1;
    for (usize index = 0; index < descs.Size(); ++index) {
        const StateTreeDataDesc& desc = descs[index];
        bool matches = false;
        if (kind == ValueKind::Struct && desc.kind == TypeKind::Struct) {
            auto type = types_.AcquireValueType(desc.type, TypeKind::Struct);
            if (!type && type.Error() == ErrorCode::OutOfMemory) {
                return Result<void>::Failure(type.Error());
            }

            matches = type && type.Value().IsA(field.value.type);
        } else if (kind == ValueKind::WeakObjectReference && desc.kind == TypeKind::Class) {
            matches = StateTreeCopyRules::ReferenceDerives(types_, desc.type, field.value.type);
        }

        if (!matches) {
            continue;
        }

        const StringView name = compiler_.ContextDataNameView(static_cast<uint16>(index));
        usize distance = 0;
        usize sum = name.ByteCount() + property.ByteCount();
        if (name.IsEmpty() || sum == 0) {
            sum = 1;
        } else {
            auto measured = LevenshteinDistance(property, name, EditDistanceCase::AsciiInsensitive);
            if (!measured) {
                Log::Error(LogStateTree,
                           "State Tree ({Asset}): context data name is too long to match context "
                           "property '{Property}' on {Node}",
                           compiler_.AssetName(), property, NodeName(target_.node));
                compiler_.Fail(measured.Error());
                return Result<void>::Success();
            }

            distance = measured.Value();
        }

        if (best == StateTreeNoContext || distance * bestSum < bestDistance * sum) {
            best = index;
            bestDistance = distance;
            bestSum = sum;
        }
    }

    if (best == StateTreeNoContext) {
        Log::Error(LogStateTree,
                   "State Tree ({Asset}): could not find matching context data for context "
                   "property '{Property}' on '{Node}'. Property must have manual binding",
                   compiler_.AssetName(), property, NodeName(target_.node));
        compiler_.Fail(ErrorCode::NotFound);
        return Result<void>::Success();
    }

    StateTreeBindingSegment segment;
    segment.field = field.id;
    const BindingInput input{descs[best].id, Span<const StateTreeBindingSegment>(),
                             Span<const StateTreeBindingSegment>(&segment, 1),
                             StateTreeTaskCompletionCondition::None};
    return CompileBinding(input, inputs, outputs);
}

Result<void> StateTreeBindingCompiler::AppendBatch(Array<PendingCopy>& copies,
                                                   const StateTreeCopyBatch& functions,
                                                   StateTreeIndex16& batch) noexcept {
    if (copies.IsEmpty()) {
        return Result<void>::Success();
    }

    // 대상 경로를 단계마다 (멤버 순번, 원소 index)로 비교하고 앞부분이 같으면 짧은 경로가 먼저다
    // (SRD54 — 통째 복사 뒤에 그 안 멤버 복사가 덮는다). 같으면 만든 순서다.
    const Span<const uint64> keys = sortKeys_.View();
    copies.Sort([keys](const PendingCopy& left, const PendingCopy& right) noexcept {
        const uint32 common = left.keyCount < right.keyCount ? left.keyCount : right.keyCount;
        for (uint32 at = 0; at < common; ++at) {
            const uint64 leftKey = keys[left.keyBegin + at];
            const uint64 rightKey = keys[right.keyBegin + at];
            if (leftKey != rightKey) {
                return leftKey < rightKey;
            }
        }

        if (left.keyCount != right.keyCount) {
            return left.keyCount < right.keyCount;
        }

        return left.order < right.order;
    });

    if (template_.copies_.Size() + copies.Size() > StateTreeMaxCopies ||
        template_.copyBatches_.Size() >= StateTreeMaxCopyBatches) {
        ReportTooManyCopies();
        return Result<void>::Success();
    }

    const uint16 begin = static_cast<uint16>(template_.copies_.Size());
    for (const PendingCopy& pending : copies.View()) {
        auto pushed = template_.copies_.TryPushBack(pending.copy);
        if (!pushed) {
            return pushed;
        }
    }

    const uint16 index = static_cast<uint16>(template_.copyBatches_.Size());
    StateTreeCopyBatch range = functions;
    range.begin = begin;
    range.end = static_cast<uint16>(template_.copies_.Size());
    auto pushed = template_.copyBatches_.TryPushBack(range);
    if (!pushed) {
        return pushed;
    }

    batch = StateTreeIndex16{index};
    return Result<void>::Success();
}

Result<bool> StateTreeBindingCompiler::AppendEnd(Side& side, StateTreeCopyEnd& end) noexcept {
    const ValueLocation& location = side.location;
    const Span<const ValueLocationStep> steps = location.Steps();
    if (template_.copySteps_.Size() + steps.Size() > StateTreeMaxCopySteps) {
        ReportTooManyCopies();
        return Result<bool>::Success(false);
    }

    end.stepsBegin = static_cast<uint16>(template_.copySteps_.Size());
    end.stepsCount = static_cast<uint8>(steps.Size());
    for (const ValueLocationStep& step : steps) {
        auto pushed = template_.copySteps_.TryPushBack(step);
        if (!pushed) {
            return Result<bool>::Failure(pushed.Error());
        }
    }

    end.whole = side.object || location.IsWholeValue();
    end.ops = location.Ops();
    end.readBit = location.ReadBit();
    end.writeBit = location.WriteBit();
    end.elementAddress = location.ElementAddress();
    end.elementOps = location.ElementOps();
    end.elementSlotAccess = location.ElementSlotAccess();
    end.slotAccess = location.SlotAccess();
    end.erasedCopy = location.ErasedCopy();
    end.arrayResize = location.ArrayResize();

    // 단계 thunk와 값 연산 표가 가리키는 등록을 template이 붙잡는다(7.2절 수명).
    for (TypeLease& lease : side.location.InstancedLeases()) {
        auto pushed = template_.bindingTypes_.TryPushBack(Move(lease));
        if (!pushed) {
            return Result<bool>::Failure(pushed.Error());
        }
    }

    auto pushedRoot = template_.bindingTypes_.TryPushBack(Move(side.root));
    if (!pushedRoot) {
        return Result<bool>::Failure(pushedRoot.Error());
    }

    return Result<bool>::Success(true);
}

Result<void> StateTreeBindingCompiler::AppendSortKeys(Side& target, PendingCopy& pending) noexcept {
    pending.keyBegin = static_cast<uint32>(sortKeys_.Size());
    pending.keyCount = static_cast<uint32>(target.stepCount);
    return VisitPathFields(target, [this](const PathStep& step, usize member,
                                          const FieldSchema&) noexcept {
        const bool element = step.selector == PathSelector::Index;
        return sortKeys_.TryPushBack((static_cast<uint64>(member) << StateTreeSortKeyMemberShift) |
                                     (element ? static_cast<uint64>(step.index) + 1 : 0));
    });
}

bool StateTreeBindingCompiler::IsEvaluationTarget() const noexcept {
    return !target_.IsParameters() && IsEvaluationNode(target_.node);
}

bool StateTreeBindingCompiler::IsEvaluationNode(uint16 node) const noexcept {
    return StateTreeIsEvaluationNode(template_.nodes_[node]->Kind());
}

bool StateTreeBindingCompiler::IsFunctionResult(const Source& source) const noexcept {
    return source.kind == SourceKind::Node &&
           template_.nodes_[source.index]->Kind() == StateTreeNodeKind::PropertyFunction;
}

StateTreeCompiler::NodeRole StateTreeBindingCompiler::ScopeRole() const noexcept {
    return compiler_.nodeBuilds_[target_.scopeNode].role;
}

StringView StateTreeBindingCompiler::EvaluationKindName() const noexcept {
    switch (template_.nodes_[target_.node]->Kind()) {
    case StateTreeNodeKind::Consideration:
        return "consideration";
    case StateTreeNodeKind::PropertyFunction:
        return "property function";
    default:
        return "condition";
    }
}

void StateTreeBindingCompiler::WarnOwnStateSource(const Source& source) const noexcept {
    const bool ownState =
        (source.kind == SourceKind::StateParameters || source.kind == SourceKind::StateEvent) &&
        source.index == target_.state;
    if (!ownState || target_.InParametersScope() ||
        ScopeRole() != StateTreeCompiler::NodeRole::Consideration) {
        return;
    }

    Log::Warning(LogStateTree,
                 "State Tree ({Asset}) state ({State}) consideration ({Node}) reads {Source} of "
                 "its own state, which is available only while the state is active",
                 compiler_.AssetName(), compiler_.StateLabel(target_.state).View(),
                 NodeName(target_.scopeNode), source.name.View());
}

bool StateTreeBindingCompiler::IsVisible(const Source& source) const noexcept {
    switch (source.kind) {
    case SourceKind::Context:
    case SourceKind::GlobalParameters:
        return true;
    case SourceKind::StateParameters:
    case SourceKind::StateEvent:
        // 그 상태의 노드와 자손의 노드·매개변수가 본다. 그 상태의 매개변수는 자기 자신과, 뒤에
        // 고르는 event를 볼 수 없다(9.4절).
        return target_.state == source.index ? !target_.InParametersScope()
                                             : IsBelowState(source.index);
    case SourceKind::TransitionEvent:
        return !target_.InParametersScope() &&
               compiler_.nodeBuilds_[target_.scopeNode].transition ==
                   StateTreeIndex16{source.index};
    case SourceKind::Node:
        return IsNodeVisible(source.index);
    }

    platform::Fatal("StateTree binding source kind is not known");
}

bool StateTreeBindingCompiler::IsNodeVisible(uint16 sourceNode) const noexcept {
    using Role = StateTreeCompiler::NodeRole;
    const StateTreeCompiler::NodeBuild& source = compiler_.nodeBuilds_[sourceNode];
    // 함수의 결과는 그것을 쓰는 대상만 본다(10.7절).
    if (source.role == Role::PropertyFunction) {
        return source.owner == target_.id;
    }

    // condition·consideration은 소스가 아니다(UE GetBindableStructs는 task만 모은다).
    if (IsEvaluationNode(sourceNode)) {
        return false;
    }

    const bool targetGlobal = target_.state == StateTreeCompiler::NoEditorParent;
    if (source.role == Role::Evaluator || source.role == Role::GlobalTask) {
        // 전역 노드는 만든 순서(evaluator → 전역 task)로 앞의 것만 본다.
        return !targetGlobal || sourceNode < target_.scopeNode;
    }

    if (targetGlobal) {
        return false;
    }

    if (source.state != target_.state) {
        return IsBelowState(source.state);
    }

    // 같은 상태: [매개변수·consideration → enter condition → task → 전환 condition] 순으로 대상을
    // 만나면 멈춘다.
    if (target_.InParametersScope()) {
        return false;
    }

    const Role role = ScopeRole();
    return role == Role::StateTask ? sourceNode < target_.scopeNode
                                   : role == Role::TransitionCondition;
}

bool StateTreeBindingCompiler::IsBelowState(uint16 ancestor) const noexcept {
    // 대상 상태에서 편집 부모로 올라간다. Subtree 상태에서 멈춘다(그 상태까지는 본다).
    uint16 state = target_.state;
    while (state != StateTreeCompiler::NoEditorParent) {
        const StateTreeCompiler::StateBuild& build = compiler_.stateBuilds_[state];
        if (build.source.object->type == StateTreeStateType::Subtree) {
            return false;
        }

        state = build.editorParent;
        if (state == ancestor && state != StateTreeCompiler::NoEditorParent) {
            return true;
        }
    }

    return false;
}

String StateTreeBindingCompiler::PathText(const Side& side) noexcept {
    String text(allocator_);
    if (side.stepCount == 0) {
        return text;
    }

    const PropertyPath path{Span<const PathStep>(side.steps, side.stepCount)};
    if (side.root.IsValid()) {
        InstancedTypes instanced(types_, side.instanced, side.stepCount);
        if (FormatPropertyPath(side.root, path, text, nullptr, &instanced)) {
            return text;
        }
    }

    // 스키마로 이름을 만들 수 없는 경로(없는 필드 등)는 필드 id로 쓴다.
    static_cast<void>(text.TryAssign(StringView()));
    for (usize index = 0; index < side.stepCount; ++index) {
        const PathStep& step = side.steps[index];
        auto part =
            step.selector == PathSelector::Index
                ? TryFormat(allocator_, "{}{}[{}]", index == 0 ? "" : ".", step.fieldId, step.index)
                : TryFormat(allocator_, "{}{}", index == 0 ? "" : ".", step.fieldId);
        if (part) {
            static_cast<void>(text.TryAppend(part.Value().View()));
        }
    }

    return text;
}

// `소스 이름` 또는 `소스 이름.경로`다.
String StateTreeBindingCompiler::SideText(StringView owner, const Side& side) noexcept {
    String text(allocator_);
    static_cast<void>(text.TryAppend(owner));
    if (side.stepCount != 0) {
        static_cast<void>(text.TryAppend("."));
        static_cast<void>(text.TryAppend(PathText(side).View()));
    }

    return text;
}

StringView StateTreeBindingCompiler::FieldName(const FieldSchema& field) noexcept {
    const Span<const char> name = field.toolName.Size() != 0 ? field.toolName : field.name;
    return StringView(name.Data(), name.Size());
}

StringView StateTreeBindingCompiler::NodeName(uint16 nodeIndex) const noexcept {
    return compiler_.NodeNameView(nodeIndex);
}

void StateTreeBindingCompiler::ReportNotVisible(StringView target, StringView source) noexcept {
    Log::Error(LogStateTree,
               "State Tree ({Asset}) {Owner}: property {Target} cannot be bound to "
               "{Source} because the binding source is not updated before the {Kind}",
               compiler_.AssetName(), target_.label.View(), target, source,
               target_.IsParameters() ? "parameters" : "node");
    compiler_.Fail(ErrorCode::InvalidArgument);
}

void StateTreeBindingCompiler::ReportTooManyCopies() noexcept {
    // 상한을 넘은 뒤의 복사·묶음마다 되풀이하지 않는다.
    if (copiesExceeded_) {
        return;
    }

    copiesExceeded_ = true;
    Log::Error(LogStateTree, "State Tree ({Asset}) {Owner}: too many property copies",
               compiler_.AssetName(), target_.label.View());
    compiler_.Fail(ErrorCode::CapacityExceeded);
}

} // namespace rocks
