#include "SmartObjectParameterWriter.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>
#include <Meta/GeneratedType.h>
#include <Object/ConstructionContext.h>
#include <Object/NativeClass.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <Object/TypeLease.h>
#include <Object/TypeRegistry.h>
#include <PropertyBinding/PropertyCopy.h>
#include <PropertyBinding/PropertyCopyRules.h>
#include <PropertyBinding/PropertyCopyValues.h>
#include <SmartObjects/SmartObjectDefinition.generated.h>
#include <SmartObjects/SmartObjectDefinition.h>
#include <SmartObjects/SmartObjectParameterBinding.h>
#include <SmartObjects/SmartObjectSlotDefinition.generated.h>
#include <SmartObjects/SmartObjectSlotDefinition.h>
#include <WorldConditions/WorldConditionSchema.generated.h>
#include <WorldConditions/WorldConditionSchema.h>

// 매개변수 값 하나를 정의 사본의 필드에 쓴다(Docs/Design/SmartObject 7.3절).
namespace rocks {

namespace {

// 저장한 정의에 없거나 고칠 수 없는 값이다. 쿠킹한 정의에서도 같은 판정이어야 하므로 편집기 전용
// 필드도 받지 않는다.
constexpr uint32 UnboundFieldFlags = static_cast<uint32>(FieldFlags::ReadOnly) |
                                     static_cast<uint32>(FieldFlags::Transient) |
                                     static_cast<uint32>(FieldFlags::EditorOnly);

bool HasName(const FieldSchema& field, StringView name) noexcept {
    return StringView(field.name.Data(), field.name.Size()) == name;
}

// 정체(자리의 id)와 매개변수 자신, 조건의 해석을 바꾸는 필드인지다.
bool IsReservedField(const TypeLease& type, const Guid& field) noexcept {
    const bool definition = type.Id() == GeneratedType<SmartObjectDefinition>::Id();
    const bool slot = type.Id() == GeneratedType<SmartObjectSlotDefinition>::Id();
    if (!definition && !slot) {
        // 정의의 조건 스키마 객체다.
        return type.IsA(ObjectTypeIdOf<WorldConditionSchema>());
    }

    for (const FieldSchema& schema : type.Schema().fields) {
        if (schema.id != field) {
            continue;
        }

        return slot ? HasName(schema, "id")
                    : HasName(schema, "parameters") || HasName(schema, "parameterBindings") ||
                          HasName(schema, "conditionSchema");
    }

    return false;
}

// 정의의 잘못으로 나는 오류인지다. 메모리 부족이나 Registry의 상태로 난 오류는 아니다.
bool IsDataError(ErrorCode error) noexcept {
    switch (error) {
    case ErrorCode::InvalidArgument:
    case ErrorCode::NotFound:
    case ErrorCode::Overflow:
    case ErrorCode::TypeMismatch:
    case ErrorCode::Unsupported:
    case ErrorCode::CapacityExceeded:
        return true;
    default:
        return false;
    }
}

// 상자는 bit 필드 하나를 bool로 담는다.
bool ReadBoxedBool(const void* value) noexcept {
    return *static_cast<const bool*>(value);
}

void WriteBoxedBool(void* value, bool bit) noexcept {
    *static_cast<bool*>(value) = bit;
}

// ReadInstancedTypesWith의 앞 단계 풀기에 쓰는 값이다.
struct ObjectRoot {
    ObjectRegistry& registry;
    const ObjectAccessContext& access;
    const TypeLease& type;
};

Result<void> ResolveObjectPrefix(const PropertyBindingPath& path, usize count, ValueLocation& out,
                                 void* user) noexcept {
    const ObjectRoot& root = *static_cast<const ObjectRoot*>(user);
    return ResolveObjectValueLocation(root.registry, root.access, root.type, path.Prefix(count),
                                      path.InstancedTypes(count), out);
}

// 값 연산 copy를 쓰는 복사는 두 끝 값 모두 복사할 수 있어야 한다. 배열 원소를 바꿔 쓰는 복사는
// 원소와 길이에 닿아야 한다(StateTree 7.7절).
bool CanCopyWith(const PropertyCopyRules::Decision& decision, const ValueLocation& from,
                 const ValueLocation& to) noexcept {
    if (decision.kind == PropertyCopyKind::Struct || decision.kind == PropertyCopyKind::Complex) {
        return from.CanCopy() && to.CanCopy();
    }

    if (decision.kind != PropertyCopyKind::PromoteArray) {
        return true;
    }

    const bool references = decision.promoteFrom == ValueKind::Opaque;
    return from.ElementAddress() != nullptr && to.ElementAddress() != nullptr &&
           to.ArrayResize() != nullptr &&
           (!references || to.ElementSlotAccess() != nullptr ||
            (to.ElementOps() != nullptr && to.ElementOps()->copy != nullptr));
}

} // namespace

Result<SmartObjectParameterWriter::Outcome>
SmartObjectParameterWriter::Rejected(IssueKind issue) noexcept {
    return Result<Outcome>::Success(Outcome{false, issue});
}

Result<SmartObjectParameterWriter::Outcome>
SmartObjectParameterWriter::Reject(IssueKind issue, ErrorCode error) noexcept {
    return IsDataError(error) ? Rejected(issue) : Result<Outcome>::Failure(error);
}

Result<SmartObjectParameterWriter::Outcome>
SmartObjectParameterWriter::OpenSource(const SmartObjectParameterBinding& binding,
                                       End& source) noexcept {
    if (parameters_.IsEmpty() || binding.source.IsEmpty() ||
        parameters_.FindDescById(binding.source[0].field) == nullptr) {
        return Rejected(IssueKind::UnknownParameter);
    }

    TypeRegistry& types = registry_.Types();
    if (source.path.Assign(binding.source.View()) != PropertyPathError::None ||
        !source.path.ReadInstancedTypes(types, parameters_.StructType(), parameters_.Data())) {
        return Rejected(IssueKind::InvalidBindingPath);
    }

    if (auto resolved = ResolveValueLocation(types, parameters_.StructType(), source.path.Path(),
                                             source.path.InstancedTypes(), source.location);
        !resolved) {
        return Reject(IssueKind::InvalidBindingPath, resolved.Error());
    }

    // 읽기만 한다. 값 자리 단계는 쓰기 가능한 주소를 받는다.
    source.value =
        ResolveValueSteps(source.location.Steps(), const_cast<void*>(parameters_.Data()));
    return source.value == nullptr ? Rejected(IssueKind::InvalidBindingPath)
                                   : Result<Outcome>::Success(Outcome{true});
}

Result<SmartObjectParameterWriter::Outcome>
SmartObjectParameterWriter::OpenTarget(const SmartObjectParameterBinding& binding,
                                       ObjectHandle object, const TypeLease& type, End& target,
                                       DetachedValue& box, usize& unitSteps) noexcept {
    if (binding.path.IsEmpty() ||
        target.path.Assign(binding.path.View()) != PropertyPathError::None) {
        return Rejected(IssueKind::InvalidBindingPath);
    }

    if (IsReservedField(type, binding.path[0].field)) {
        return Rejected(IssueKind::ReservedBindingTarget);
    }

    // 필드를 통째로 꺼낸다. 강한 참조를 담은 struct는 꺼낼 수 없으므로 그 안의 멤버를 꺼낸다.
    // 예: StateTreeReference의 parameters.
    const PathTarget staged = PathTarget::Staged(transaction_, object);
    for (unitSteps = 1; box.IsEmpty(); ++unitSteps) {
        // 상자에 담는 단위는 원소가 아니라 필드다.
        PathStep steps[MaxPropertyPathSteps];
        for (usize index = 0; index < unitSteps; ++index) {
            steps[index] = target.path.steps[index];
        }

        steps[unitSteps - 1] = PathStep{target.path.steps[unitSteps - 1].fieldId};
        PropertyPathFailure failure;
        const PropertyPath path{Span<const PathStep>(steps, unitSteps)};
        const auto detached = PathDetach(registry_, access_, staged, path, box, &failure);
        if (detached) {
            break;
        }

        const bool holdsReference = failure.reason == PropertyPathError::NotCopyable;
        if (!holdsReference || unitSteps == target.path.stepCount) {
            return Reject(holdsReference ? IssueKind::IncompatibleBinding
                                         : IssueKind::InvalidBindingPath,
                          detached.Error());
        }
    }

    ObjectRoot root{registry_, access_, type};
    PropertyBindingPath unit = target.path;
    unit.stepCount = unitSteps;
    unit.steps[unitSteps - 1] = PathStep{unit.steps[unitSteps - 1].fieldId};
    ValueLocation unitLocation;
    if (auto resolved = ResolveObjectPrefix(unit, unitSteps, unitLocation, &root); !resolved) {
        return Reject(IssueKind::InvalidBindingPath, resolved.Error());
    }

    const usize skipped = unitLocation.Steps().Size();
    if (!target.path.ReadInstancedTypesWith(registry_.Types(), &ResolveObjectPrefix, &root,
                                            box.Value(), skipped)) {
        return Rejected(IssueKind::InvalidBindingPath);
    }

    if (auto resolved =
            ResolveObjectPrefix(target.path, target.path.stepCount, target.location, &root);
        !resolved) {
        return Reject(IssueKind::InvalidBindingPath, resolved.Error());
    }

    if ((target.location.Flags() & UnboundFieldFlags) != 0) {
        return Rejected(IssueKind::InvalidBindingPath);
    }

    const Span<const ValueLocationStep> located = target.location.Steps();
    target.boxedBit = unitSteps == target.path.stepCount && target.location.IsBit();
    target.value =
        target.boxedBit
            ? box.Value()
            : ResolveValueSteps(located.Mid(skipped, located.Size() - skipped), box.Value());
    return target.value == nullptr ? Rejected(IssueKind::InvalidBindingPath)
                                   : Result<Outcome>::Success(Outcome{true});
}

Result<SmartObjectParameterWriter::Outcome>
SmartObjectParameterWriter::CopyValue(End& source, End& target) noexcept {
    TypeRegistry& types = registry_.Types();
    const PropertyCopyRules::Decision decision =
        PropertyCopyRules::Decide(types, PropertyCopyRules::EndTypeOf(types, source.location),
                                  PropertyCopyRules::EndTypeOf(types, target.location));
    if (!decision.compatible || !CanCopyWith(decision, source.location, target.location)) {
        return Rejected(IssueKind::IncompatibleBinding);
    }

    PropertyCopy copy;
    copy.kind = decision.kind;
    copy.promoteFrom = decision.promoteFrom;
    copy.promoteTo = decision.promoteTo;
    PropertyCopyRules::DescribeEnd(source.location, copy.source);
    PropertyCopyRules::DescribeEnd(target.location, copy.target);
    PropertyCopyRules::KeepUsedColumns(decision.kind, copy.source, copy.target);
    if (target.boxedBit) {
        copy.target.readBit = &ReadBoxedBool;
        copy.target.writeBit = &WriteBoxedBool;
    }

    const auto written = PropertyCopyValues::Copy(copy, copy.source, source.value, copy.target,
                                                  target.value, allocator_);
    return written ? Result<Outcome>::Success(Outcome{true})
                   : Reject(IssueKind::IncompatibleBinding, written.Error());
}

Result<SmartObjectParameterWriter::Outcome>
SmartObjectParameterWriter::Write(const SmartObjectParameterBinding& binding, ObjectHandle object,
                                  const TypeLease& targetType) noexcept {
    End source;
    if (auto opened = OpenSource(binding, source); !opened || !opened.Value().written) {
        return opened;
    }

    // 상자의 값은 게시할 때 객체의 것이 된다.
    DetachedValue box(registry_.ObjectAllocator());
    End target;
    usize unitSteps = 0;
    if (auto opened = OpenTarget(binding, object, targetType, target, box, unitSteps);
        !opened || !opened.Value().written) {
        return opened;
    }

    if (auto copied = CopyValue(source, target); !copied || !copied.Value().written) {
        return copied;
    }

    PathStep steps[MaxPropertyPathSteps];
    for (usize index = 0; index < unitSteps; ++index) {
        steps[index] = target.path.steps[index];
    }

    steps[unitSteps - 1] = PathStep{target.path.steps[unitSteps - 1].fieldId};
    PreparedAttach prepared;
    if (auto located =
            PathPrepareAttach(registry_, access_, PathTarget::Staged(transaction_, object),
                              PropertyPath{Span<const PathStep>(steps, unitSteps)}, box, prepared);
        !located) {
        // 형식은 이미 맞다. struct의 검증 hook이 값을 거부했다.
        return Reject(IssueKind::RejectedBindingValue, located.Error());
    }

    if (auto published = prepared.Publish(); !published) {
        return Result<Outcome>::Failure(published.Error());
    }

    return Result<Outcome>::Success(Outcome{true});
}

} // namespace rocks
