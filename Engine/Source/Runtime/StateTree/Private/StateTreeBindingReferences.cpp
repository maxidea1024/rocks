#include "StateTreeBindingCompiler.h"

#include "StateTreeLog.h"

#include <Core/Move.h>
#include <Object/RuntimeTypeOps.h>
#include <Platform/Fatal.h>
#include <StateTree/StateTreeParameterRef.generated.h>
#include <StateTree/StateTreeParameterRef.h>
#include <StateTree/StateTreePropertyRef.generated.h>
#include <StateTree/StateTreePropertyRef.h>

// property ref 컴파일이다(UE FStateTreePropertyBindingCompiler::CompileReferences — Docs/Design/
// StateTree 8.7절). 대상 순(노드 번호 순)으로 부르므로 볼 수 있는 소스 노드의 ref는 늘 먼저 풀려
// 있다.
namespace rocks {

namespace {

// 참조 표 상한이다(uint16 범위 — 0xFFFF는 무효 번호).
constexpr usize StateTreeMaxPropertyReferences = StateTreeIndex16::InvalidValue;

bool SameStep(const ValueLocationStep& left, const ValueLocationStep& right) noexcept {
    return left.kind == right.kind && left.slotPart == right.slotPart &&
           left.index == right.index && left.member == right.member &&
           left.element == right.element && left.instanced == right.instanced &&
           left.instancedType == right.instancedType && left.bagLayout == right.bagLayout;
}

bool Accepts(Span<const StateTreePropertyRefType> types,
             const StateTreePropertyRefType& type) noexcept {
    for (const StateTreePropertyRefType& accepted : types) {
        if (accepted == type) {
            return true;
        }
    }

    return false;
}

// 끝 값의 property ref 형식이다. struct 통째는 어느 ref도 받지 않는다(빈 형식).
StateTreePropertyRefType ReferenceTypeOf(const ValueLocation& location) noexcept {
    if (location.IsWholeValue()) {
        return StateTreePropertyRefType{};
    }

    if (location.Kind() == ValueKind::Array) {
        return StateTreePropertyRefType{ValueKind::Array, TypeId{}, location.ElementKind(),
                                        location.ElementTargetType()};
    }

    return StateTreePropertyRefType{location.Kind(), location.TargetType(), ValueKind::Opaque,
                                    TypeId{}};
}

// C++ 값과 주고받는 복사 종류다(소스 형식이 기대 형식과 같음을 본 뒤에 부른다).
StateTreeCopyKind ReferenceCopyKind(TypeRegistry& types, const ValueLocation& location) noexcept {
    const StateTreeCopyRules::EndType source = StateTreeCopyRules::EndTypeOf(types, location);
    StateTreeCopyRules::EndType native = source;
    native.bit = false;
    native.erased = false;
    const StateTreeCopyRules::Decision decision = StateTreeCopyRules::Decide(types, source, native);
    if (!decision.compatible) {
        platform::Fatal("StateTree property reference type has no copy");
    }

    return decision.kind;
}

// C++ 값으로 읽고 쓸 수 있는지다(값 연산 copy 또는 형식 지움 배열의 원소 함수).
bool CanReadAndWrite(const ValueLocation& location, StateTreeCopyKind kind) noexcept {
    if (kind != StateTreeCopyKind::PromoteArray) {
        return location.CanCopy();
    }

    return location.ElementAddress() != nullptr && location.ArrayResize() != nullptr &&
           (location.ElementSlotAccess() != nullptr ||
            (location.ElementOps() != nullptr && location.ElementOps()->copy != nullptr));
}

} // namespace

bool StateTreeBindingCompiler::IsReference(const ValueLocation& location) noexcept {
    return IsParameterReference(location) ||
           (!location.IsWholeValue() && location.Kind() == ValueKind::Struct &&
            location.TargetType() == GeneratedType<StateTreePropertyRef>::Id());
}

bool StateTreeBindingCompiler::IsParameterReference(const ValueLocation& location) noexcept {
    return !location.IsWholeValue() && location.Kind() == ValueKind::Struct &&
           location.TargetType() == GeneratedType<StateTreeParameterRef>::Id();
}

Result<bool> StateTreeBindingCompiler::HoldsReference(const Side& side) noexcept {
    using Held = Result<bool>;
    constexpr auto isReference = [](const ValueType& type) noexcept {
        return type.kind == ValueKind::Struct &&
               (type.type == GeneratedType<StateTreeParameterRef>::Id() ||
                type.type == GeneratedType<StateTreePropertyRef>::Id());
    };
    const ValueLocation& location = side.location;
    if (location.IsWholeValue()) {
        return HoldsType(types_, allocator_, side.root.Schema(), isReference);
    }

    const ValueType type = ValueKindIsContainer(location.Kind())
                               ? ValueType{location.ElementKind(), location.ElementTargetType()}
                               : ValueType{location.Kind(), location.TargetType()};
    if (type.kind != ValueKind::Struct || isReference(type)) {
        return Held::Success(isReference(type));
    }

    auto lease = types_.AcquireValueType(type.type, TypeKind::Struct);
    return lease ? HoldsType(types_, allocator_, lease.Value().Schema(), isReference)
                 : Held::Failure(lease.Error());
}

bool StateTreeBindingCompiler::IsReferenceField(const FieldSchema& field) noexcept {
    return field.value.kind == ValueKind::Struct &&
           field.value.type == GeneratedType<StateTreePropertyRef>::Id();
}

bool StateTreeBindingCompiler::IsParameterReferenceField(const FieldSchema& field) noexcept {
    return field.value.kind == ValueKind::Struct &&
           field.value.type == GeneratedType<StateTreeParameterRef>::Id();
}

StateTreeBindingCompiler::ReferenceValue
StateTreeBindingCompiler::ReferenceIn(const Side& side, const void* value) noexcept {
    // 값 자리 단계는 쓰기 가능한 주소를 받는다. 값은 이 컴파일이 만드는 template의 기본값이다.
    void* const at = ResolveValueSteps(side.location.Steps(), const_cast<void*>(value));
    ReferenceValue found;
    if (at == nullptr) {
        return found;
    }

    if (IsParameterReference(side.location)) {
        auto* const reference = static_cast<StateTreeParameterRef*>(at);
        found.parameterType = reference->Type();
        found.optional = reference->optional;
        found.index = &reference->index;
        return found;
    }

    auto* const reference = static_cast<StateTreePropertyRef*>(at);
    found.nodeTypes = reference->Types();
    found.optional = reference->optional;
    found.index = &reference->index;
    return found;
}

// 매개변수의 ref는 형식을 저장하는 StateTreeParameterRef이고, 노드의 ref는 StateTreePropertyRef다.
// event payload의 ref는 가리킬 노드가 없다.
bool StateTreeBindingCompiler::CheckReferencePlaces(const Side& target, const Side& source,
                                                    const Source& info) noexcept {
    const bool sourceIsReference = !source.object && IsReference(source.location);
    const bool misplacedTarget = !target_.IsParameters() && IsParameterReference(target.location);
    if (misplacedTarget || (sourceIsReference && info.kind == SourceKind::Node &&
                            IsParameterReference(source.location))) {
        const String path = misplacedTarget ? PathText(target) : SideText(info.name.View(), source);
        Log::Error(LogStateTree,
                   "State Tree ({Asset}) {Owner}: parameter reference {Path} can only be used in "
                   "parameters",
                   compiler_.AssetName(), target_.label.View(), path.View());
        compiler_.Fail(ErrorCode::InvalidArgument);
        return false;
    }

    const bool usableSource =
        !sourceIsReference || info.kind == SourceKind::Node ||
        ((info.kind == SourceKind::StateParameters || info.kind == SourceKind::GlobalParameters) &&
         IsParameterReference(source.location));
    if (!usableSource || (target_.IsParameters() && !IsParameterReference(target.location))) {
        Log::Error(LogStateTree,
                   "State Tree ({Asset}) {Owner}: property reference in parameters or an event "
                   "is not supported yet",
                   compiler_.AssetName(), target_.label.View());
        compiler_.Fail(ErrorCode::Unsupported);
        return false;
    }

    return true;
}

Result<void> StateTreeBindingCompiler::CompileReference(Side& target, Side& source,
                                                        const Source& info) noexcept {
    using Done = Result<void>;
    if (!CheckReferencePlaces(target, source, info)) {
        return Done::Success();
    }

    // 경로의 마지막 멤버가 ref다(바깥 struct의 용도 플래그는 ref의 것이 아니다).
    bool usage = false;
    auto visited = VisitPathFields(
        target, [&usage](const PathStep&, usize, const FieldSchema& field) noexcept {
            usage = (field.flags & BindingUsageFieldFlags) != 0;
            return Done::Success();
        });
    if (!visited) {
        return visited;
    }

    const String targetText = PathText(target);
    if (usage) {
        Log::Error(LogStateTree,
                   "State Tree ({Asset}) {Owner}: property reference {Path} can not have a "
                   "binding usage",
                   compiler_.AssetName(), target_.label.View(), targetText.View());
        compiler_.Fail(ErrorCode::InvalidArgument);
        return Done::Success();
    }

    const ReferenceValue reference = ReferenceIn(target, target_.value);
    if (reference.index == nullptr) {
        Log::Error(LogStateTree,
                   "State Tree ({Asset}) {Owner}: property reference {Path} is not in the default "
                   "value",
                   compiler_.AssetName(), target_.label.View(), targetText.View());
        compiler_.Fail(ErrorCode::NotFound);
        return Done::Success();
    }

    // 에셋 기본값에 실행 중 값을 대입했으면 옛 번호가 들어 있다.
    *reference.index = StateTreeIndex16{};
    if (reference.Types().IsEmpty()) {
        Log::Error(LogStateTree,
                   "State Tree ({Asset}) {Owner}: property reference {Path} has no type",
                   compiler_.AssetName(), target_.label.View(), targetText.View());
        compiler_.Fail(ErrorCode::InvalidArgument);
        return Done::Success();
    }

    if (!source.object && IsParameterReference(source.location)) {
        // 번호는 부르는 연결 상태마다 다르므로 실행이 그 자리에서 읽는다(SRD85).
        const ReferenceValue from = ReferenceIn(source, info.value);
        if (from.index == nullptr || !Accepts(reference.Types(), from.parameterType)) {
            ReportIncompatibleReference(target, source, info);
            return Done::Success();
        }

        auto indirect =
            AppendReference(source, info, from.parameterType, StateTreeCopyKind::Plain, true);
        if (!indirect) {
            return Done::Failure(indirect.Error());
        }

        *reference.index = indirect.Value();
        return Done::Success();
    }

    if (!source.object && IsReference(source.location)) {
        ChainReference(reference, target, source, info);
        return Done::Success();
    }

    bool accessible = info.kind != SourceKind::Context;
    if (info.kind == SourceKind::Node) {
        auto output = PassesOutput(source);
        if (!output) {
            return Done::Failure(output.Error());
        }

        accessible = output.Value();
    }

    const String sourceText = SideText(info.name.View(), source);
    if (!accessible) {
        Log::Error(LogStateTree,
                   "State Tree ({Asset}) {Owner}: property {Target} cannot reference {Source}, it "
                   "is not an output, a parameter or an event",
                   compiler_.AssetName(), target_.label.View(), targetText.View(),
                   sourceText.View());
        compiler_.Fail(ErrorCode::InvalidArgument);
        return Done::Success();
    }

    const StateTreePropertyRefType type = ReferenceTypeOf(source.location);
    if (!Accepts(reference.Types(), type)) {
        ReportIncompatibleReference(target, source, info);
        return Done::Success();
    }

    const StateTreeCopyKind kind = ReferenceCopyKind(types_, source.location);
    if (!CanReadAndWrite(source.location, kind)) {
        Log::Error(LogStateTree,
                   "State Tree ({Asset}) {Owner}: property {Path} can't be "
                   "copied",
                   compiler_.AssetName(), target_.label.View(), sourceText.View());
        compiler_.Fail(ErrorCode::Unsupported);
        return Done::Success();
    }

    auto index = AppendReference(source, info, type, kind, false);
    if (!index) {
        return Done::Failure(index.Error());
    }

    *reference.index = index.Value();
    return Done::Success();
}

void StateTreeBindingCompiler::ChainReference(const ReferenceValue& reference, const Side& target,
                                              const Side& source, const Source& info) noexcept {
    // 노드를 모두 푼 뒤에 상태 매개변수를 푼다.
    if (!target_.IsParameters() && info.index >= target_.node) {
        platform::Fatal("StateTree property reference source is compiled after its target");
    }

    const ReferenceValue from = ReferenceIn(source, info.value);
    const String sourceText = SideText(info.name.View(), source);
    if (from.index == nullptr || !from.index->IsValid()) {
        // 묶이지 않은 소스를 가리키는 선택 ref는 자기도 묶이지 않은 채다(UE :472).
        if (!reference.optional) {
            Log::Error(LogStateTree,
                       "State Tree ({Asset}) {Owner}: referenced {Source} is not bound",
                       compiler_.AssetName(), target_.label.View(), sourceText.View());
            compiler_.Fail(ErrorCode::InvalidArgument);
        }

        return;
    }

    // 소스 ref가 받을 수 있는 형식은 모두 대상도 받아야 한다.
    for (const StateTreePropertyRefType& type : from.Types()) {
        if (!Accepts(reference.Types(), type)) {
            ReportIncompatibleReference(target, source, info);
            return;
        }
    }

    *reference.index = *from.index;
}

Result<StateTreeIndex16>
StateTreeBindingCompiler::AppendReference(Side& source, const Source& info,
                                          const StateTreePropertyRefType& type,
                                          StateTreeCopyKind kind, bool indirect) noexcept {
    using Appended = Result<StateTreeIndex16>;
    const StateTreeIndex16 same = FindReference(source, info);
    if (same.IsValid()) {
        return Appended::Success(same);
    }

    if (template_.propertyReferences_.Size() >= StateTreeMaxPropertyReferences) {
        ReportTooManyCopies();
        return Appended::Success(StateTreeIndex16{});
    }

    StateTreePropertyReference reference;
    reference.sourceHandle = info.handle;
    reference.sourceType = source.root.Id();
    reference.type = type;
    reference.kind = kind;
    reference.indirect = indirect;
    auto end = AppendEnd(source, reference.source);
    if (!end) {
        return Appended::Failure(end.Error());
    }

    if (!end.Value()) {
        return Appended::Success(StateTreeIndex16{});
    }

    // 묶음 상자끼리의 복사는 쓰지 않는다(C++ 값과만 주고받는다).
    reference.source.erasedCopy = nullptr;
    const StateTreeIndex16 index{static_cast<uint16>(template_.propertyReferences_.Size())};
    auto pushed = template_.propertyReferences_.TryPushBack(reference);
    return pushed ? Appended::Success(index) : Appended::Failure(pushed.Error());
}

StateTreeIndex16 StateTreeBindingCompiler::FindReference(const Side& source,
                                                         const Source& info) const noexcept {
    const Span<const ValueLocationStep> steps = source.location.Steps();
    const Span<const StateTreePropertyReference> references = template_.propertyReferences_.View();
    for (usize index = 0; index < references.Size(); ++index) {
        const StateTreePropertyReference& reference = references[index];
        // bit 멤버의 단계는 bit를 담은 struct까지라 읽는 함수로 가린다.
        if (reference.sourceHandle != info.handle || reference.source.stepsCount != steps.Size() ||
            reference.source.readBit != source.location.ReadBit()) {
            continue;
        }

        const Span<const ValueLocationStep> existing =
            template_.copySteps_.View().Slice(reference.source.stepsBegin, steps.Size());
        bool same = true;
        for (usize at = 0; at < steps.Size() && same; ++at) {
            same = SameStep(existing[at], steps[at]);
        }

        if (same) {
            return StateTreeIndex16{static_cast<uint16>(index)};
        }
    }

    return StateTreeIndex16{};
}

Result<bool> StateTreeBindingCompiler::PassesOutput(Side& side) noexcept {
    bool output = false;
    auto visited =
        VisitPathFields(side, [&output](const PathStep&, usize, const FieldSchema& field) noexcept {
            output = output || HasFlag(field.flags, FieldFlags::BindOutput);
            return Result<void>::Success();
        });
    return visited ? Result<bool>::Success(output) : Result<bool>::Failure(visited.Error());
}

Result<void> StateTreeBindingCompiler::CheckReferenceField(const TypeLease& instanceType,
                                                           const FieldSchema& field, bool bound,
                                                           bool required) noexcept {
    using Checked = Result<void>;
    // 묶인 ref의 문제는 CompileReference가 이미 알렸다.
    if (bound) {
        return Checked::Success();
    }

    if ((field.flags & BindingUsageFieldFlags) != 0) {
        Log::Error(LogStateTree,
                   "State Tree ({Asset}) {Owner}: property reference {Path} can not have a "
                   "binding usage",
                   compiler_.AssetName(), target_.label.View(), FieldName(field));
        compiler_.Fail(ErrorCode::InvalidArgument);
        return Checked::Success();
    }

    Side side;
    auto root = instanceType.Clone();
    if (!root) {
        return Checked::Failure(root.Error());
    }

    side.root = Move(root.Value());
    side.steps[0] = PathStep{field.id};
    side.stepCount = 1;
    auto resolved = ResolveSide(side);
    if (!resolved) {
        return Checked::Failure(resolved.Error());
    }

    if (!resolved.Value()) {
        return Checked::Success();
    }

    const ReferenceValue reference = ReferenceIn(side, target_.value);
    if (reference.index == nullptr) {
        platform::Fatal("StateTree property reference member has no address");
    }

    *reference.index = StateTreeIndex16{};
    if (required && !reference.optional) {
        Log::Error(LogStateTree,
                   "State Tree ({Asset}) {Owner}: property reference {Path} is expected to have a "
                   "binding",
                   compiler_.AssetName(), target_.label.View(), FieldName(field));
        compiler_.Fail(ErrorCode::InvalidArgument);
    }

    return Checked::Success();
}

Result<void>
StateTreeBindingCompiler::CheckParameterReferences(Span<const uint32> bindings) noexcept {
    const bool required = template_.states_[target_.state].type != StateTreeStateType::Subtree;
    for (const FieldSchema& field : target_.type->Schema().fields) {
        if (!IsParameterReferenceField(field)) {
            continue;
        }

        auto checked =
            CheckReferenceField(*target_.type, field, IsFieldBound(bindings, field.id), required);
        if (!checked) {
            return checked;
        }
    }

    return Result<void>::Success();
}

void StateTreeBindingCompiler::ReportIncompatibleReference(const Side& target, const Side& source,
                                                           const Source& info) noexcept {
    const String targetText = PathText(target);
    const String sourceText = SideText(info.name.View(), source);
    Log::Error(LogStateTree,
               "State Tree ({Asset}) {Owner}: property {Target} cannot reference {Source}, types "
               "are incompatible",
               compiler_.AssetName(), target_.label.View(), targetText.View(), sourceText.View());
    compiler_.Fail(ErrorCode::TypeMismatch);
}

} // namespace rocks
