#include "StateTreeBindingCompiler.h"

#include "StateTreeLog.h"

#include <Base/NumericLimits.h>
#include <Core/Move.h>
#include <Core/Text/EditDistance.h>
#include <Core/Text/StringBuilder.h>
#include <Object/RuntimeTypeOps.h>
#include <Object/TypeRegistry.h>
#include <StateTree/Runtime/StateTreeRuntimeNode.h>

// StateTree property binding 컴파일이다(Docs/Design/StateTree 7.4–7.7절). 소스 찾기·접근 규칙·경로
// 풀기·호환은 이 파일, 호환 표는 StateTreeCopyRules.cpp다.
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

// 필드의 실효 이름이다(도구 이름, 없으면 C++ 이름).
StringView FieldName(const FieldSchema& field) noexcept {
    const Span<const char> name = field.toolName.Size() != 0 ? field.toolName : field.name;
    return StringView(name.Data(), name.Size());
}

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
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    out = Move(lease.Value());
    return Result<void>::Success();
}

StateTreeBindingCompiler::StateTreeBindingCompiler(StateTreeCompiler& compiler) noexcept
    : compiler_(compiler), template_(*compiler.template_), types_(compiler.assets_.Types()),
      allocator_(compiler.allocator_), sortKeys_(compiler.allocator_) {
}

Result<void> StateTreeBindingCompiler::Compile() noexcept {
    const Span<const StateTreePropertyBinding> bindings = compiler_.tree_.object->bindings.View();

    // (대상 노드 번호 << 32 | 에셋 순번)이다 — 정렬하면 노드 번호 순, 같은 노드 안은 에셋 순이다.
    Array<uint64> targets(allocator_);
    auto reserved = targets.TryReserve(bindings.Size());
    if (!reserved) {
        return reserved;
    }

    for (usize index = 0; index < bindings.Size(); ++index) {
        const Guid& id = bindings[index].target.structId;
        const StateTreeIndex16 node = template_.FindNode(id);
        if (!node.IsValid()) {
            Log::Error(LogStateTree, "State Tree ({Asset}) binding target ({Id}) not found",
                       compiler_.AssetName(), id);
            compiler_.Fail(ErrorCode::NotFound);
            continue;
        }

        if (!template_.nodes_[node.value]->instanceDataHandle_.IsValid()) {
            Log::Error(LogStateTree, "State Tree ({Asset}) binding target ({Id}) has no data",
                       compiler_.AssetName(), id);
            compiler_.Fail(ErrorCode::InvalidArgument);
            continue;
        }

        static_cast<void>(targets.TryPushBack(
            (static_cast<uint64>(node.value) << StateTreeSortKeyMemberShift) | index));
    }

    targets.Sort([](uint64 left, uint64 right) noexcept { return left < right; });

    Array<uint32> nodeBindings(allocator_);
    usize at = 0;
    for (usize node = 0; node < template_.nodes_.Size(); ++node) {
        nodeBindings.Clear();
        while (at < targets.Size() && (targets[at] >> StateTreeSortKeyMemberShift) == node) {
            auto pushed = nodeBindings.TryPushBack(static_cast<uint32>(targets[at]));
            if (!pushed) {
                return pushed;
            }

            ++at;
        }

        if (!template_.nodes_[node]->instanceDataHandle_.IsValid()) {
            continue;
        }

        auto compiled = CompileNode(static_cast<uint16>(node), nodeBindings.View());
        if (!compiled) {
            return compiled;
        }
    }

    return compiler_.EndStage();
}

Result<void> StateTreeBindingCompiler::CompileNode(uint16 nodeIndex,
                                                   Span<const uint32> bindings) noexcept {
    StateTreeRuntimeNode& node = *template_.nodes_[nodeIndex];
    const StateTreeInstanceValue& instance =
        template_.instanceTemplates_[node.instanceTemplateIndex_.value];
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
            auto cloned = instance.Type().Clone();
            if (cloned) {
                target.root = Move(cloned.Value());
                if (ConvertPath(nodeIndex, binding.target.segments.View(), instance.Data(),
                                target)) {
                    path = PathText(target);
                }
            }

            Log::Error(LogStateTree,
                       "State Tree ({Asset}) node ({Node}): property {Path} is bound "
                       "twice",
                       compiler_.AssetName(), NodeName(nodeIndex), path.View());
            compiler_.Fail(ErrorCode::InvalidArgument);
            continue;
        }

        const BindingInput input{binding.source.structId, binding.source.segments.View(),
                                 binding.target.segments.View()};
        auto compiled = CompileBinding(nodeIndex, input, inputs, outputs);
        if (!compiled) {
            return compiled;
        }
    }

    auto checked = CheckUsage(nodeIndex, instance.Type(), bindings, inputs, outputs);
    if (!checked) {
        return checked;
    }

    auto appendedInputs = AppendBatch(nodeIndex, inputs, node.bindingsBatch_);
    if (!appendedInputs) {
        return appendedInputs;
    }

    return AppendBatch(nodeIndex, outputs, node.outputBindingsBatch_);
}

Result<void> StateTreeBindingCompiler::CompileBinding(uint16 nodeIndex, const BindingInput& binding,
                                                      Array<PendingCopy>& inputs,
                                                      Array<PendingCopy>& outputs) noexcept {
    const StateTreeRuntimeNode& node = *template_.nodes_[nodeIndex];
    const StateTreeInstanceValue& instance =
        template_.instanceTemplates_[node.instanceTemplateIndex_.value];

    // 1. 대상 경로(빈 경로는 받지 않는다 — UE도 같은 뜻의 Error).
    if (binding.targetSegments.IsEmpty()) {
        Log::Error(LogStateTree,
                   "State Tree ({Asset}) node ({Node}): target struct can not be bound directly",
                   compiler_.AssetName(), NodeName(nodeIndex));
        compiler_.Fail(ErrorCode::InvalidArgument);
        return Result<void>::Success();
    }

    Side target;
    auto targetType = instance.Type().Clone();
    if (!targetType) {
        return Result<void>::Failure(targetType.Error());
    }

    target.root = Move(targetType.Value());
    if (!ConvertPath(nodeIndex, binding.targetSegments, instance.Data(), target)) {
        return Result<void>::Success();
    }

    auto targetResolved = ResolveSide(nodeIndex, target);
    if (!targetResolved) {
        return Result<void>::Failure(targetResolved.Error());
    }

    if (!targetResolved.Value()) {
        return Result<void>::Success();
    }

    // 2. 소스: 찾기 → 접근 규칙 → 경로(7.5절).
    Side source;
    StateTreeDataHandle sourceHandle;
    String sourceName(allocator_);
    uint16 sourceNode = StateTreeIndex16::InvalidValue;
    auto opened = OpenSource(nodeIndex, binding, source, sourceHandle, sourceName, sourceNode);
    if (!opened) {
        return Result<void>::Failure(opened.Error());
    }

    if (!opened.Value()) {
        return Result<void>::Success();
    }

    if (sourceNode != StateTreeIndex16::InvalidValue && !IsVisible(sourceNode, nodeIndex)) {
        const String targetText = PathText(target);
        Log::Error(LogStateTree,
                   "State Tree ({Asset}) node ({Node}): property {Target} cannot be bound to "
                   "{Source} because the binding source is not updated before the node",
                   compiler_.AssetName(), NodeName(nodeIndex), targetText.View(),
                   sourceName.View());
        compiler_.Fail(ErrorCode::InvalidArgument);
        return Result<void>::Success();
    }

    if (source.object && !binding.sourceSegments.IsEmpty()) {
        Log::Error(LogStateTree,
                   "State Tree ({Asset}) node ({Node}): binding into object members is not "
                   "supported yet ({Source})",
                   compiler_.AssetName(), NodeName(nodeIndex), sourceName.View());
        compiler_.Fail(ErrorCode::Unsupported);
        return Result<void>::Success();
    }

    if (!source.object) {
        const void* sourceValue = nullptr;
        if (sourceNode != StateTreeIndex16::InvalidValue) {
            const StateTreeRuntimeNode& sourceRuntime = *template_.nodes_[sourceNode];
            sourceValue =
                template_.instanceTemplates_[sourceRuntime.instanceTemplateIndex_.value].Data();
        }

        if (!ConvertPath(nodeIndex, binding.sourceSegments, sourceValue, source)) {
            return Result<void>::Success();
        }

        auto sourceResolved = ResolveSide(nodeIndex, source);
        if (!sourceResolved) {
            return Result<void>::Failure(sourceResolved.Error());
        }

        if (!sourceResolved.Value()) {
            return Result<void>::Success();
        }
    }

    // 3. 출력 binding(대상 첫 멤버 BindOutput — 7.6절 3).
    const bool output = HasFlag(target.location.RootFieldFlags(), FieldFlags::BindOutput);
    const StateTreeCompiler::NodeRole role = compiler_.nodeBuilds_[nodeIndex].role;
    if (output && (role == StateTreeCompiler::NodeRole::EnterCondition ||
                   role == StateTreeCompiler::NodeRole::TransitionCondition)) {
        Log::Error(LogStateTree,
                   "State Tree ({Asset}) node ({Node}): output binding on condition is not "
                   "supported",
                   compiler_.AssetName(), NodeName(nodeIndex));
        compiler_.Fail(ErrorCode::Unsupported);
        return Result<void>::Success();
    }

    const String sourceText = SideText(sourceName.View(), source);
    if (output && source.object) {
        const String targetText = PathText(target);
        Log::Error(LogStateTree,
                   "State Tree ({Asset}) node ({Node}): output property {Target} cannot be bound "
                   "to object {Source}",
                   compiler_.AssetName(), NodeName(nodeIndex), targetText.View(),
                   sourceText.View());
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
                       "State Tree ({Asset}) node ({Node}): binding object {Source} to the soft "
                       "reference {Target} is not supported yet",
                       compiler_.AssetName(), NodeName(nodeIndex), sourceText.View(),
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
    } else {
        const StateTreeCopyRules::EndType sourceEnd = EndTypeOf(source);
        const StateTreeCopyRules::EndType targetEnd = EndTypeOf(target);
        decision = output ? StateTreeCopyRules::Decide(types_, targetEnd, sourceEnd)
                          : StateTreeCopyRules::Decide(types_, sourceEnd, targetEnd);
    }

    if (!decision.compatible) {
        const String targetText = PathText(target);
        Log::Error(LogStateTree,
                   "State Tree ({Asset}) node ({Node}): cannot copy properties between {Source} "
                   "and {Target}, properties are incompatible",
                   compiler_.AssetName(), NodeName(nodeIndex), sourceText.View(),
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
                   (referenceElements && (to.location.ElementOps() == nullptr ||
                                          to.location.ElementOps()->copy == nullptr))) {
            uncopyable = &to;
        }
    }

    if (uncopyable != nullptr) {
        const String text =
            uncopyable == &source ? SideText(sourceName.View(), source) : PathText(target);
        Log::Error(LogStateTree,
                   "State Tree ({Asset}) node ({Node}): property {Path} can't be "
                   "copied",
                   compiler_.AssetName(), NodeName(nodeIndex), text.View());
        compiler_.Fail(ErrorCode::Unsupported);
        return Result<void>::Success();
    }

    // 6. 복사를 만든다(정렬 키는 lease를 옮기기 전에 — InstancedStruct 단계 형식을 쓴다).
    PendingCopy pending;
    pending.copy.sourceHandle = sourceHandle;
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

    auto sourceAppended = AppendEnd(nodeIndex, source, pending.copy.source);
    if (!sourceAppended) {
        return Result<void>::Failure(sourceAppended.Error());
    }

    if (!sourceAppended.Value()) {
        return Result<void>::Success();
    }

    auto targetAppended = AppendEnd(nodeIndex, target, pending.copy.target);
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

    return (output ? outputs : inputs).TryPushBack(pending);
}

Result<bool> StateTreeBindingCompiler::OpenSource(uint16 targetNode, const BindingInput& binding,
                                                  Side& source, StateTreeDataHandle& handle,
                                                  String& sourceName, uint16& sourceNode) noexcept {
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
                       "State Tree ({Asset}) node ({Node}): binding source ({Id}) type can't be "
                       "acquired ({Code})",
                       compiler_.AssetName(), NodeName(targetNode), binding.sourceId,
                       ErrorCodeName(type.Error()));
            compiler_.Fail(type.Error());
            return Opened::Success(false);
        }

        source.root = Move(type.Value());
        source.object = desc.kind != TypeKind::Struct;
        handle = desc.handle;
        static_cast<void>(
            sourceName.TryAssign(compiler_.ContextDataNameView(static_cast<uint16>(index))));
        return Opened::Success(true);
    }

    const StateTreeIndex16 node = template_.FindNode(binding.sourceId);
    if (!node.IsValid()) {
        Log::Error(LogStateTree,
                   "State Tree ({Asset}) node ({Node}): could not find binding source ({Id})",
                   compiler_.AssetName(), NodeName(targetNode), binding.sourceId);
        compiler_.Fail(ErrorCode::NotFound);
        return Opened::Success(false);
    }

    const StateTreeRuntimeNode& runtime = *template_.nodes_[node.value];
    if (!runtime.instanceDataHandle_.IsValid()) {
        Log::Error(LogStateTree,
                   "State Tree ({Asset}) node ({Node}): binding source ({Id}) has no data",
                   compiler_.AssetName(), NodeName(targetNode), binding.sourceId);
        compiler_.Fail(ErrorCode::InvalidArgument);
        return Opened::Success(false);
    }

    auto type = template_.instanceTemplates_[runtime.instanceTemplateIndex_.value].Type().Clone();
    if (!type) {
        return Opened::Failure(type.Error());
    }

    source.root = Move(type.Value());
    handle = runtime.instanceDataHandle_;
    sourceNode = node.value;
    static_cast<void>(sourceName.TryAssign(NodeName(node.value)));
    return Opened::Success(true);
}

bool StateTreeBindingCompiler::ConvertPath(uint16 targetNode,
                                           Span<const StateTreeBindingSegment> segments,
                                           const void* value, Side& side) noexcept {
    if (segments.Size() > MaxPropertyPathSteps) {
        Log::Error(LogStateTree,
                   "State Tree ({Asset}) node ({Node}): failed to resolve binding path of {Count} "
                   "segments: {Reason}",
                   compiler_.AssetName(), NodeName(targetNode), segments.Size(),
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
                       "State Tree ({Asset}) node ({Node}): failed to resolve binding path: "
                       "array index {Index} is negative",
                       compiler_.AssetName(), NodeName(targetNode), segment.arrayIndex);
            compiler_.Fail(ErrorCode::InvalidArgument);
            return false;
        }

        side.instanced[index] = segment.instancedType;
    }

    if (value != nullptr) {
        FillInstancedFromValue(side, value);
    }

    return true;
}

// 노드 instance 기본값을 경로대로 따라가 InstancedStruct에 지금 담긴 형식을 쓴다(UE
// UpdateSegmentsFromValue — 저장된 형식은 쓰지 않는다). 따라갈 수 없으면 그 단계 형식을 비워 둔다
// (풀기가 InstancedEmpty 등으로 알린다).
void StateTreeBindingCompiler::FillInstancedFromValue(Side& side, const void* value) noexcept {
    for (usize index = 0; index < side.stepCount; ++index) {
        side.instanced[index] = TypeId{};
    }

    for (usize index = 0; index + 1 < side.stepCount; ++index) {
        ValueLocation prefix;
        const PropertyPath path{Span<const PathStep>(side.steps, index + 1)};
        auto resolved = ResolveValueLocation(types_, side.root, path,
                                             Span<const TypeId>(side.instanced, index + 1), prefix);
        if (!resolved) {
            return;
        }

        if (prefix.Kind() != ValueKind::InstancedStruct || prefix.InstancedContent() == nullptr) {
            continue;
        }

        // 읽기만 한다(값 자리 단계는 쓰기 가능한 주소를 받는다).
        void* at = ResolveValueSteps(prefix.Steps(), const_cast<void*>(value));
        if (at == nullptr) {
            return;
        }

        const TypeLease* type = nullptr;
        if (prefix.InstancedContent()(at, type) != nullptr && type != nullptr) {
            side.instanced[index] = type->Id();
        }
    }
}

Result<bool> StateTreeBindingCompiler::ResolveSide(uint16 targetNode, Side& side) noexcept {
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
               "State Tree ({Asset}) node ({Node}): failed to resolve binding path {Path}: "
               "{Reason}",
               compiler_.AssetName(), NodeName(targetNode), text.View(),
               PropertyPathErrorName(failure.reason));
    compiler_.Fail(resolved.Error());
    return Result<bool>::Success(false);
}

Result<void> StateTreeBindingCompiler::CheckUsage(uint16 nodeIndex, const TypeLease& instanceType,
                                                  Span<const uint32> bindings,
                                                  Array<PendingCopy>& inputs,
                                                  Array<PendingCopy>& outputs) noexcept {
    const Span<const StateTreePropertyBinding> all = compiler_.tree_.object->bindings.View();
    const TypeSchema& schema = instanceType.Schema();
    for (const FieldSchema& field : schema.fields) {
        const bool input = HasFlag(field.flags, FieldFlags::BindInput) &&
                           !HasFlag(field.flags, FieldFlags::BindOptional);
        const bool context = HasFlag(field.flags, FieldFlags::BindContext);
        if (!input && !context) {
            continue;
        }

        // 그 멤버를 첫 세그먼트로 하는 binding이 있으면 묶였다(풀기에 실패했어도 — 오류는 한 번).
        bool bound = false;
        for (const uint32 binding : bindings) {
            const Span<const StateTreeBindingSegment> segments =
                all[binding].target.segments.View();
            if (!segments.IsEmpty() && segments[0].field == field.id) {
                bound = true;
                break;
            }
        }

        if (bound) {
            continue;
        }

        if (input) {
            Log::Error(LogStateTree,
                       "State Tree ({Asset}): input property '{Property}' on {Node} is expected to "
                       "have a binding",
                       compiler_.AssetName(), FieldName(field), NodeName(nodeIndex));
            compiler_.Fail(ErrorCode::InvalidArgument);
            continue;
        }

        auto contextBound = BindContext(nodeIndex, field, inputs, outputs);
        if (!contextBound) {
            return contextBound;
        }
    }

    return Result<void>::Success();
}

// binding이 없는 Context 멤버를 형식·이름이 맞는 문맥 data 통째에 묶는다(UE FindContextData).
Result<void> StateTreeBindingCompiler::BindContext(uint16 nodeIndex, const FieldSchema& field,
                                                   Array<PendingCopy>& inputs,
                                                   Array<PendingCopy>& outputs) noexcept {
    const ValueKind kind = field.value.kind;
    const StringView property = FieldName(field);
    if (kind != ValueKind::Struct && kind != ValueKind::WeakObjectReference) {
        Log::Error(LogStateTree,
                   "State Tree ({Asset}): the type of context property '{Property}' on {Node} is "
                   "expected to be object reference or struct",
                   compiler_.AssetName(), property, NodeName(nodeIndex));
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
                           compiler_.AssetName(), property, NodeName(nodeIndex));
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
                   compiler_.AssetName(), property, NodeName(nodeIndex));
        compiler_.Fail(ErrorCode::NotFound);
        return Result<void>::Success();
    }

    StateTreeBindingSegment segment;
    segment.field = field.id;
    const BindingInput input{descs[best].id, Span<const StateTreeBindingSegment>(),
                             Span<const StateTreeBindingSegment>(&segment, 1)};
    return CompileBinding(nodeIndex, input, inputs, outputs);
}

Result<void> StateTreeBindingCompiler::AppendBatch(uint16 nodeIndex, Array<PendingCopy>& copies,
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
        ReportTooManyCopies(nodeIndex);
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
    auto pushed = template_.copyBatches_.TryPushBack(
        StateTreeCopyBatch{begin, static_cast<uint16>(template_.copies_.Size())});
    if (!pushed) {
        return pushed;
    }

    batch = StateTreeIndex16{index};
    return Result<void>::Success();
}

Result<bool> StateTreeBindingCompiler::AppendEnd(uint16 nodeIndex, Side& side,
                                                 StateTreeCopyEnd& end) noexcept {
    const ValueLocation& location = side.location;
    const Span<const ValueLocationStep> steps = location.Steps();
    if (template_.copySteps_.Size() + steps.Size() > StateTreeMaxCopySteps) {
        ReportTooManyCopies(nodeIndex);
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
    StructView view = target.root.Struct();
    usize instancedAt = 0;
    for (usize index = 0; index < target.stepCount; ++index) {
        const PathStep& step = target.steps[index];
        const usize member = view.FieldIndex(step.fieldId);
        const bool element = step.selector == PathSelector::Index;
        const uint64 key = (static_cast<uint64>(member) << StateTreeSortKeyMemberShift) |
                           (element ? static_cast<uint64>(step.index) + 1 : 0);
        auto pushed = sortKeys_.TryPushBack(key);
        if (!pushed) {
            return pushed;
        }

        if (index + 1 == target.stepCount) {
            break;
        }

        // 풀기가 성공한 경로라 다음 단계는 struct 멤버이거나 InstancedStruct 담긴 형식이다.
        const FieldSchema& field = view.Schema().fields[member];
        const ValueType value = element ? field.element : field.value;
        if (value.kind == ValueKind::Struct) {
            view = view.FieldStruct(member);
        } else {
            view = target.location.InstancedLeases()[instancedAt++].Struct();
        }
    }

    return Result<void>::Success();
}

bool StateTreeBindingCompiler::IsVisible(uint16 sourceNode, uint16 targetNode) const noexcept {
    using Role = StateTreeCompiler::NodeRole;
    const StateTreeCompiler::NodeBuild& source = compiler_.nodeBuilds_[sourceNode];
    const StateTreeCompiler::NodeBuild& target = compiler_.nodeBuilds_[targetNode];
    // condition은 소스가 아니다(UE GetBindableStructs는 task만 모은다).
    if (source.role == Role::EnterCondition || source.role == Role::TransitionCondition) {
        return false;
    }

    const bool sourceGlobal = source.role == Role::Evaluator || source.role == Role::GlobalTask;
    const bool targetGlobal = target.role == Role::Evaluator || target.role == Role::GlobalTask;
    if (sourceGlobal) {
        // 전역 노드는 만든 순서(evaluator → 전역 task)로 앞의 것만 본다.
        return !targetGlobal || sourceNode < targetNode;
    }

    if (targetGlobal) {
        return false;
    }

    // 대상 상태에서 편집 부모로 올라가며(Subtree 상태에서 멈춤 — 그 상태 포함) 소스 상태를 찾는다.
    uint16 state = target.state;
    while (state != StateTreeCompiler::NoEditorParent) {
        if (state == source.state) {
            if (state != target.state) {
                return true;
            }

            // 같은 상태: [enter condition → task → 전환 condition] 순으로 대상을 만나면 멈춘다.
            if (target.role == Role::StateTask) {
                return sourceNode < targetNode;
            }

            return target.role == Role::TransitionCondition;
        }

        const StateTreeCompiler::StateBuild& build = compiler_.stateBuilds_[state];
        if (build.source.object->type == StateTreeStateType::Subtree) {
            break;
        }

        state = build.editorParent;
    }

    return false;
}

StateTreeCopyRules::EndType StateTreeBindingCompiler::EndTypeOf(const Side& side) noexcept {
    const ValueLocation& location = side.location;
    StateTreeCopyRules::EndType type;
    type.kind = location.Kind();
    type.target = location.TargetType();
    type.elementKind = location.ElementKind();
    type.elementTarget = location.ElementTargetType();
    type.keyKind = location.KeyKind();
    type.keyTarget = location.KeyTargetType();
    type.elementCount = location.ElementCount();
    type.bit = location.IsBit();
    type.whole = location.IsWholeValue();
    if (type.kind == ValueKind::Enum) {
        type.underlying = EnumUnderlying(type.target);
    }

    if (type.kind == ValueKind::Array && type.elementKind == ValueKind::Enum) {
        type.elementUnderlying = EnumUnderlying(type.elementTarget);
    }

    return type;
}

ValueKind StateTreeBindingCompiler::EnumUnderlying(TypeId type) noexcept {
    auto lease = types_.AcquireValueType(type, TypeKind::Enum);
    return lease ? lease.Value().Enum().underlying : ValueKind::Opaque;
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

StringView StateTreeBindingCompiler::NodeName(uint16 nodeIndex) const noexcept {
    return compiler_.NodeNameView(nodeIndex);
}

void StateTreeBindingCompiler::ReportTooManyCopies(uint16 nodeIndex) noexcept {
    // 상한을 넘은 뒤의 복사·묶음마다 되풀이하지 않는다.
    if (copiesExceeded_) {
        return;
    }

    copiesExceeded_ = true;
    Log::Error(LogStateTree, "State Tree ({Asset}) node ({Node}): too many property copies",
               compiler_.AssetName(), NodeName(nodeIndex));
    compiler_.Fail(ErrorCode::CapacityExceeded);
}

} // namespace rocks
