#include "StateTreeBindingCompiler.h"
#include "StateTreeLog.h"

#include <Platform/Fatal.h>
#include <StateTree/Runtime/StateTreeRuntimeTask.h>
#include <StateTree/StateTreeCompletionDispatcher.h>
#include <StateTree/StateTreeDelegateDispatcher.generated.h>
#include <StateTree/StateTreeDelegateListener.generated.h>
#include <StateTree/StateTreeParameterRef.generated.h>
#include <StateTree/StateTreeParameterRef.h>
#include <StateTree/StateTreePropertyRef.generated.h>
#include <StateTree/StateTreeTransition.generated.h>

// delegate binding 컴파일이다(UE
// CompileDelegateDispatchers·CompileTaskCompletionDelegateDispatchers·CompileDelegateListeners와
// OnDelegate 전환 — Docs/Design/StateTree 9.12절). dispatcher 번호를 두 쪽 instance 기본값과 압축
// 전환에 쓴다.
namespace rocks {

namespace {

// dispatcher·listener 번호 상한이다(uint16 범위 — 0xFFFF는 무효 번호).
constexpr usize StateTreeMaxDelegates = StateTreeIndex16::InvalidValue;

// 전환에서 묶을 수 있는 하나뿐인 멤버다(C++ 이름).
constexpr StringView StateTreeTransitionListenerName = "delegateListener";

bool IsStructValue(const ValueLocation& location, TypeId type) noexcept {
    return !location.IsWholeValue() && location.Kind() == ValueKind::Struct &&
           location.TargetType() == type;
}

// StateTreeTransition::delegateListener의 필드 id다.
Guid TransitionListenerField() noexcept {
    for (const FieldSchema& field : GeneratedType<StateTreeTransition>::Schema().fields) {
        if (StringView(field.name.Data(), field.name.Size()) == StateTreeTransitionListenerName) {
            return field.id;
        }
    }

    platform::Fatal("StateTreeTransition has no delegate listener");
}

} // namespace

bool StateTreeBindingCompiler::IsDispatcher(const ValueLocation& location) noexcept {
    return IsStructValue(location, GeneratedType<StateTreeDelegateDispatcher>::Id());
}

bool StateTreeBindingCompiler::IsListener(const ValueLocation& location) noexcept {
    return IsStructValue(location, GeneratedType<StateTreeDelegateListener>::Id());
}

bool StateTreeBindingCompiler::IsListenerField(const FieldSchema& field) noexcept {
    return field.value.kind == ValueKind::Struct &&
           field.value.type == GeneratedType<StateTreeDelegateListener>::Id();
}

void* StateTreeBindingCompiler::DefaultIn(const Side& side, const void* value) noexcept {
    // 값 자리 단계는 쓰기 가능한 주소를 받는다. 값은 이 컴파일이 만드는 template의 기본값이다.
    return ResolveValueSteps(side.location.Steps(), const_cast<void*>(value));
}

bool StateTreeBindingCompiler::IsDelegateType(const ValueType& type) noexcept {
    return type.kind == ValueKind::Struct &&
           (type.type == GeneratedType<StateTreeDelegateDispatcher>::Id() ||
            type.type == GeneratedType<StateTreeDelegateListener>::Id());
}

Result<bool> StateTreeBindingCompiler::HoldsDelegate(const ValueType& type) noexcept {
    using Held = Result<bool>;
    if (type.kind != ValueKind::Struct) {
        return Held::Success(false);
    }

    if (IsDelegateType(type)) {
        return Held::Success(true);
    }

    auto lease = types_.AcquireValueType(type.type, TypeKind::Struct);
    return lease ? HoldsDelegate(lease.Value().Schema()) : Held::Failure(lease.Error());
}

Result<bool> StateTreeBindingCompiler::HoldsDelegate(const TypeSchema& schema) noexcept {
    return HoldsType(types_, allocator_, schema, IsDelegateType);
}

Result<bool> StateTreeBindingCompiler::HoldsType(TypeRegistry& types, Allocator& allocator,
                                                 const TypeSchema& schema,
                                                 TypeMatch matches) noexcept {
    using Held = Result<bool>;
    // 배열을 거쳐 자기를 담는 형식이 있으므로 본 형식을 기억한다.
    Array<TypeId> seen(allocator);
    auto found = CollectInnerStructs(schema, matches, seen);
    for (usize index = 0; found && !found.Value() && index < seen.Size(); ++index) {
        auto lease = types.AcquireValueType(seen[index], TypeKind::Struct);
        if (!lease) {
            return Held::Failure(lease.Error());
        }

        found = CollectInnerStructs(lease.Value().Schema(), matches, seen);
    }

    return found;
}

Result<bool> StateTreeBindingCompiler::CollectInnerStructs(const TypeSchema& schema,
                                                           TypeMatch matches,
                                                           Array<TypeId>& seen) noexcept {
    using Found = Result<bool>;
    for (const FieldSchema& field : schema.fields) {
        const ValueType& inner = FieldTargetType(field);
        if (inner.kind != ValueKind::Struct || IsEventField(field)) {
            continue;
        }

        if (matches(inner)) {
            return Found::Success(true);
        }

        bool known = false;
        for (const TypeId& id : seen) {
            known = known || id == inner.type;
        }

        if (known) {
            continue;
        }

        if (auto pushed = seen.TryPushBack(inner.type); !pushed) {
            return Found::Failure(pushed.Error());
        }
    }

    return Found::Success(false);
}

Result<bool> StateTreeBindingCompiler::HoldsDelegate(const Side& side) noexcept {
    const ValueLocation& location = side.location;
    // 노드 instance나 매개변수 묶음 통째다.
    if (location.IsWholeValue()) {
        return HoldsDelegate(side.root.Schema());
    }

    return HoldsDelegate(ValueKindIsContainer(location.Kind())
                             ? ValueType{location.ElementKind(), location.ElementTargetType()}
                             : ValueType{location.Kind(), location.TargetType()});
}

Result<void> StateTreeBindingCompiler::CheckExecutionRuntimeData() noexcept {
    using Done = Result<void>;
    for (const UniquePtr<StateTreeRuntimeNode>& node : template_.nodes_.View()) {
        if (!node->ExecutionRuntimeIndex().IsValid()) {
            continue;
        }

        const TypeSchema& schema =
            template_.executionRuntimeTemplates_[node->ExecutionRuntimeIndex().value]
                .Type()
                .Schema();
        auto held = HoldsType(types_, allocator_, schema, [](const ValueType& type) noexcept {
            return IsDelegateType(type) ||
                   (type.kind == ValueKind::Struct &&
                    (type.type == GeneratedType<StateTreePropertyRef>::Id() ||
                     type.type == GeneratedType<StateTreeParameterRef>::Id()));
        });
        if (!held) {
            return Done::Failure(held.Error());
        }

        if (held.Value()) {
            Log::Error(LogStateTree,
                       "State Tree ({Asset}) node ({Node}) execution runtime data type {Type} "
                       "can't have a property reference or a delegate",
                       compiler_.AssetName(), node->NodeName(),
                       StringView(schema.name.Data(), schema.name.Size()));
            compiler_.Fail(ErrorCode::Unsupported);
        }
    }

    return Done::Success();
}

Result<void> StateTreeBindingCompiler::ResetDelegates() noexcept {
    using Done = Result<void>;
    for (const UniquePtr<StateTreeRuntimeNode>& node : template_.nodes_.View()) {
        if (!node->instanceDataHandle_.IsValid()) {
            continue;
        }

        const StateTreeInstanceValue& instance =
            template_.instanceTemplates_[node->instanceTemplateIndex_.value];
        Side side;
        auto root = instance.Type().Clone();
        if (!root) {
            return Done::Failure(root.Error());
        }

        side.root = Move(root.Value());
        auto reset = ResetDelegatesIn(instance.Type().Schema(), instance.Data(), side);
        if (!reset) {
            return reset;
        }
    }

    return Done::Success();
}

Result<void> StateTreeBindingCompiler::ResetDelegatesIn(const TypeSchema& schema,
                                                        const void* instance, Side& side) noexcept {
    using Done = Result<void>;
    // 더 깊은 자리는 binding 경로도 닿지 못한다.
    if (side.stepCount == MaxPropertyPathSteps) {
        return Done::Success();
    }

    for (const FieldSchema& field : schema.fields) {
        const bool items = ValueKindTakesIndex(field.value.kind);
        if (IsEventField(field) || (!items && field.value.kind != ValueKind::Struct)) {
            continue;
        }

        const ValueType& type = FieldTargetType(field);
        auto held = HoldsDelegate(type);
        if (!held) {
            return Done::Failure(held.Error());
        }

        if (!held.Value()) {
            continue;
        }

        // 배열의 길이는 값마다 다르다 — 주소가 없으면 끝이다.
        const uint32 limit = !items                                       ? 1
                             : field.value.kind == ValueKind::StaticArray ? field.maxElements
                                                                          : MaxArrayElements;
        for (uint32 item = 0; item < limit; ++item) {
            side.steps[side.stepCount] =
                items ? PathStep{field.id, item, PathSelector::Index} : PathStep{field.id};
            ++side.stepCount;
            auto reset = ResetDelegateAt(type, instance, side);
            --side.stepCount;
            if (!reset) {
                return Done::Failure(reset.Error());
            }

            if (!reset.Value()) {
                break;
            }
        }
    }

    return Done::Success();
}

Result<bool> StateTreeBindingCompiler::ResetDelegateAt(const ValueType& type, const void* instance,
                                                       Side& side) noexcept {
    using Found = Result<bool>;
    auto resolved = ResolveSide(side);
    if (!resolved || !resolved.Value()) {
        return resolved;
    }

    void* const value = DefaultIn(side, instance);
    if (value == nullptr) {
        return Found::Success(false);
    }

    if (type.type == GeneratedType<StateTreeDelegateDispatcher>::Id()) {
        *static_cast<StateTreeDelegateDispatcher*>(value) = StateTreeDelegateDispatcher{};
        return Found::Success(true);
    }

    if (type.type == GeneratedType<StateTreeDelegateListener>::Id()) {
        *static_cast<StateTreeDelegateListener*>(value) = StateTreeDelegateListener{};
        return Found::Success(true);
    }

    auto lease = types_.AcquireValueType(type.type, TypeKind::Struct);
    if (!lease) {
        return Found::Failure(lease.Error());
    }

    auto inner = ResetDelegatesIn(lease.Value().Schema(), instance, side);
    return inner ? Found::Success(true) : Found::Failure(inner.Error());
}

Result<void> StateTreeBindingCompiler::CompileListener(const BindingInput& binding,
                                                       Side& target) noexcept {
    using Done = Result<void>;
    const String targetText = PathText(target);
    if (!IsListener(target.location)) {
        ReportBadCompletion();
        return Done::Success();
    }

    if (target_.IsParameters() || IsEvaluationTarget()) {
        Log::Error(LogStateTree,
                   "State Tree ({Asset}) {Owner}: delegate listener {Target} must be on a task or "
                   "an evaluator",
                   compiler_.AssetName(), target_.label.View(), targetText.View());
        compiler_.Fail(ErrorCode::InvalidArgument);
        return Done::Success();
    }

    // 마지막 멤버가 listener다. BindInput은 "이어야 함"이라 된다.
    bool badUsage = false;
    auto visited = VisitPathFields(
        target, [&badUsage](const PathStep&, usize, const FieldSchema& field) noexcept {
            badUsage = HasFlag(field.flags, FieldFlags::BindOutput) ||
                       HasFlag(field.flags, FieldFlags::BindContext);
            return Done::Success();
        });
    if (!visited) {
        return visited;
    }

    if (badUsage) {
        ReportListenerUsage(targetText.View());
        return Done::Success();
    }

    auto dispatcher = FindDispatcher(binding, targetText.View(), true);
    if (!dispatcher) {
        return Done::Failure(dispatcher.Error());
    }

    if (!dispatcher.Value().IsValid()) {
        return Done::Success();
    }

    auto* const listener =
        static_cast<StateTreeDelegateListener*>(DefaultIn(target, target_.value));
    if (listener == nullptr) {
        ReportNoDelegate(targetText.View());
        return Done::Success();
    }

    if (listenerCount_ >= StateTreeMaxDelegates) {
        ReportTooManyDelegates();
        return Done::Success();
    }

    listener->dispatcher = dispatcher.Value();
    listener->index = StateTreeIndex16{static_cast<uint16>(listenerCount_)};
    ++listenerCount_;
    return Done::Success();
}

Result<StateTreeIndex16> StateTreeBindingCompiler::FindDispatcher(const BindingInput& binding,
                                                                  StringView targetText,
                                                                  bool checkVisible) noexcept {
    using Found = Result<StateTreeIndex16>;
    if (binding.completion != StateTreeTaskCompletionCondition::None) {
        return FindCompletionDispatcher(binding, targetText, checkVisible);
    }

    // 전환에만 묶은 함수는 노드가 되지 않아 소스로 열리지 않는다.
    if (const auto* const function = compiler_.FindFunction(binding.sourceId);
        function != nullptr) {
        ReportBadDispatcher(targetText, compiler_.FunctionLabel(*function).View());
        return Found::Success(StateTreeIndex16{});
    }

    Side source;
    Source info(allocator_);
    auto opened = OpenSource(binding, source, info);
    if (!opened) {
        return Found::Failure(opened.Error());
    }

    if (!opened.Value()) {
        return Found::Success(StateTreeIndex16{});
    }

    // 알릴 수 있는 것은 evaluator와 task의 instance뿐이다.
    if (info.kind != SourceKind::Node || IsEvaluationNode(info.index)) {
        ReportBadDispatcher(targetText, info.name.View());
        return Found::Success(StateTreeIndex16{});
    }

    if (checkVisible && !IsVisible(info)) {
        ReportNotVisible(targetText, info.name.View());
        return Found::Success(StateTreeIndex16{});
    }

    if (!ConvertPath(binding.sourceSegments, info.value, source)) {
        return Found::Success(StateTreeIndex16{});
    }

    auto resolved = ResolveSide(source);
    if (!resolved) {
        return Found::Failure(resolved.Error());
    }

    if (!resolved.Value()) {
        return Found::Success(StateTreeIndex16{});
    }

    const String sourceText = SideText(info.name.View(), source);
    if (!IsDispatcher(source.location)) {
        ReportBadDispatcher(targetText, sourceText.View());
        return Found::Success(StateTreeIndex16{});
    }

    auto* const dispatcher =
        static_cast<StateTreeDelegateDispatcher*>(DefaultIn(source, info.value));
    if (dispatcher == nullptr) {
        ReportNoDelegate(sourceText.View());
        return Found::Success(StateTreeIndex16{});
    }

    // 이 컴파일이 준 번호만 믿는다(안쪽 멤버에는 앞 컴파일의 번호가 남아 있을 수 있다).
    if (dispatcher->index.IsValid() && dispatcher->index.value < dispatchers_.Size() &&
        dispatchers_[dispatcher->index.value] == dispatcher) {
        return Found::Success(dispatcher->index);
    }

    auto added = AddDispatcher(dispatcher);
    if (added) {
        dispatcher->index = added.Value();
    }

    return added;
}

Result<StateTreeIndex16> StateTreeBindingCompiler::FindCompletionDispatcher(
    const BindingInput& binding, StringView targetText, bool checkVisible) noexcept {
    using Found = Result<StateTreeIndex16>;
    const StateTreeIndex16 node = template_.FindNode(binding.sourceId);
    if (!node.IsValid() || template_.nodes_[node.value]->Kind() != StateTreeNodeKind::Task ||
        !binding.sourceSegments.IsEmpty()) {
        ReportBadCompletion();
        return Found::Success(StateTreeIndex16{});
    }

    if (checkVisible && !IsNodeVisible(node.value)) {
        ReportNotVisible(targetText, NodeName(node.value));
        return Found::Success(StateTreeIndex16{});
    }

    for (const StateTreeCompletionDispatcher& entry : template_.completionDispatchers_.View()) {
        if (entry.node == node && entry.condition == binding.completion) {
            return Found::Success(entry.dispatcher);
        }
    }

    auto added = AddDispatcher(nullptr);
    if (!added || !added.Value().IsValid()) {
        return added;
    }

    auto pushed = template_.completionDispatchers_.TryPushBack(
        StateTreeCompletionDispatcher{node, binding.completion, added.Value()});
    if (!pushed) {
        return Found::Failure(pushed.Error());
    }

    static_cast<StateTreeRuntimeTask&>(*template_.nodes_[node.value]).hasCompletionDispatcher_ =
        true;
    return added;
}

Result<StateTreeIndex16>
StateTreeBindingCompiler::AddDispatcher(const StateTreeDelegateDispatcher* dispatcher) noexcept {
    using Added = Result<StateTreeIndex16>;
    if (dispatchers_.Size() >= StateTreeMaxDelegates) {
        ReportTooManyDelegates();
        return Added::Success(StateTreeIndex16{});
    }

    const StateTreeIndex16 index{static_cast<uint16>(dispatchers_.Size())};
    auto pushed = dispatchers_.TryPushBack(dispatcher);
    return pushed ? Added::Success(index) : Added::Failure(pushed.Error());
}

Result<void> StateTreeBindingCompiler::CompileTransition(uint16 transition,
                                                         Span<const uint32> bindings) noexcept {
    using Done = Result<void>;
    const Span<const StateTreePropertyBinding> all = compiler_.tree_.object->bindings.View();
    target_ = Target(allocator_);
    target_.label = compiler_.TransitionLabel(transition);
    const Guid listenerField = TransitionListenerField();
    const StateTreePropertyBinding* listener = nullptr;
    for (const uint32 index : bindings) {
        const Span<const StateTreeBindingSegment> segments = all[index].target.segments.View();
        if (segments.Size() != 1 || segments[0].field != listenerField ||
            segments[0].arrayIndex != StateTreeBindingNoIndex) {
            Log::Error(LogStateTree,
                       "State Tree ({Asset}) {Where}: only the delegate listener of a transition "
                       "can be bound",
                       compiler_.AssetName(), target_.label.View());
            compiler_.Fail(ErrorCode::InvalidArgument);
            continue;
        }

        if (listener != nullptr) {
            Log::Error(LogStateTree,
                       "State Tree ({Asset}) {Owner}: property {Path} is bound "
                       "twice",
                       compiler_.AssetName(), target_.label.View(),
                       StateTreeTransitionListenerName);
            compiler_.Fail(ErrorCode::InvalidArgument);
            continue;
        }

        listener = &all[index];
    }

    StateTreeCompactTransition& compact = template_.transitions_[transition];
    if (compact.trigger != StateTreeTransitionTrigger::OnDelegate) {
        return Done::Success();
    }

    if (listener == nullptr) {
        // 경로가 틀린 binding은 이미 알렸다.
        if (bindings.IsEmpty()) {
            Log::Error(LogStateTree,
                       "State Tree ({Asset}) {Where}: On Delegate transition requires to be bound "
                       "to some delegate dispatcher",
                       compiler_.AssetName(), target_.label.View());
            compiler_.Fail(ErrorCode::InvalidArgument);
        }

        return Done::Success();
    }

    // 부모 상태의 전환이 자식 상태의 task를 들을 수 있으므로 접근 규칙은 보지 않는다.
    auto dispatcher = FindDispatcher(InputOf(*listener), StateTreeTransitionListenerName, false);
    if (!dispatcher) {
        return Done::Failure(dispatcher.Error());
    }

    compact.requiredDelegate = dispatcher.Value();
    return Done::Success();
}

void StateTreeBindingCompiler::ReportListenerUsage(StringView path) noexcept {
    Log::Error(LogStateTree,
               "State Tree ({Asset}) {Owner}: delegate listener {Path} can only have the input "
               "binding usage",
               compiler_.AssetName(), target_.label.View(), path);
    compiler_.Fail(ErrorCode::InvalidArgument);
}

void StateTreeBindingCompiler::ReportDelegateCopy(StringView path) noexcept {
    Log::Error(LogStateTree,
               "State Tree ({Asset}) {Owner}: delegate {Path} can only be bound between a "
               "dispatcher and a listener",
               compiler_.AssetName(), target_.label.View(), path);
    compiler_.Fail(ErrorCode::TypeMismatch);
}

void StateTreeBindingCompiler::ReportBadDispatcher(StringView target, StringView source) noexcept {
    Log::Error(
        LogStateTree,
        "State Tree ({Asset}) {Owner}: delegate listener {Target} cannot listen to {Source}, "
        "it is not a delegate dispatcher",
        compiler_.AssetName(), target_.label.View(), target, source);
    compiler_.Fail(ErrorCode::TypeMismatch);
}

void StateTreeBindingCompiler::ReportBadCompletion() noexcept {
    Log::Error(LogStateTree,
               "State Tree ({Asset}) {Owner}: task completion binding needs a task with an empty "
               "source path and a delegate listener",
               compiler_.AssetName(), target_.label.View());
    compiler_.Fail(ErrorCode::InvalidArgument);
}

void StateTreeBindingCompiler::ReportNoDelegate(StringView path) noexcept {
    Log::Error(LogStateTree,
               "State Tree ({Asset}) {Owner}: delegate {Path} is not in the default value",
               compiler_.AssetName(), target_.label.View(), path);
    compiler_.Fail(ErrorCode::NotFound);
}

void StateTreeBindingCompiler::ReportTooManyDelegates() noexcept {
    // 한 번만 알린다.
    if (!delegatesExceeded_) {
        Log::Error(LogStateTree, "State Tree ({Asset}) has too many bound delegates",
                   compiler_.AssetName());
        delegatesExceeded_ = true;
    }

    compiler_.Fail(ErrorCode::CapacityExceeded);
}

} // namespace rocks
