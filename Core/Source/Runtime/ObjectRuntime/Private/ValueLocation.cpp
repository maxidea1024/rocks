#include <Object/ValueLocation.h>

#include <Core/Move.h>
#include <Object/InstancedStruct.h>
#include <Object/RuntimeTypeOps.h>
#include <Object/TypeRegistry.h>

// 값 자리 풀기 구현이다(Docs/Design/StateTree/07-PropertyBinding.ko.md 7.2절).
namespace rocks {

namespace {

// 내부 값(FieldSchema::element)이 있는 컨테이너 종류다.
bool HasContainedValue(ValueKind kind) noexcept {
    return kind == ValueKind::Array || kind == ValueKind::StaticArray || kind == ValueKind::Map ||
           kind == ValueKind::Set || kind == ValueKind::Optional;
}

} // namespace

// ValueLocation을 채운다(ResolveValueLocation만 쓴다).
struct ValueLocationBuilder {
    static void Reset(ValueLocation& out) noexcept {
        out = ValueLocation();
    }

    static void Push(ValueLocation& out, const ValueLocationStep& step) noexcept {
        out.steps_[out.stepCount_++] = step;
    }

    static void HoldLease(ValueLocation& out, TypeLease lease) noexcept {
        out.leases_[out.leaseCount_++] = Move(lease);
    }

    static void SetWhole(ValueLocation& out, const TypeLease& root) noexcept {
        out.whole_ = true;
        out.kind_ = ValueKind::Struct;
        out.targetType_ = root.Id();
        out.canCopy_ = root.StructOps().copy != nullptr;
    }

    // wholeField는 끝 값이 원소가 아니라 필드 통째일 때 그 필드다(컨테이너 내부 형식·N·resize).
    static void SetEnd(ValueLocation& out, const ValueType& value, const FieldSchema* wholeField,
                       const RuntimeStructFieldOps& member, const RuntimeValueOps* ops,
                       uint32 flags, uint32 rootFlags) noexcept {
        out.kind_ = value.kind;
        out.targetType_ = value.type;
        if (value.kind == ValueKind::InstancedStruct) {
            out.instancedContent_ = member.instancedContent;
        }

        if (wholeField != nullptr && HasContainedValue(value.kind)) {
            out.elementKind_ = wholeField->element.kind;
            out.elementTargetType_ = wholeField->element.type;
            if (value.kind == ValueKind::Array || value.kind == ValueKind::StaticArray) {
                out.targetType_ = wholeField->element.type;
                out.elementAddress_ = member.element;
                out.elementOps_ = member.elementValue;
            }

            if (value.kind == ValueKind::StaticArray) {
                out.elementCount_ = wholeField->maxElements;
            }

            if (value.kind == ValueKind::Array) {
                out.arrayResize_ = member.resize;
            }

            if (value.kind == ValueKind::Map) {
                out.keyKind_ = wholeField->key.kind;
                out.keyTargetType_ = wholeField->key.type;
            }
        }

        out.ops_ = ops;
        out.canCopy_ = ops != nullptr && ops->copy != nullptr;
        out.flags_ = flags;
        out.rootFieldFlags_ = rootFlags;
    }

    static void SetBit(ValueLocation& out, const RuntimeStructFieldOps& member, uint32 flags,
                       uint32 rootFlags) noexcept {
        out.kind_ = ValueKind::Bool;
        out.bit_ = true;
        out.canCopy_ = true;
        out.readBit_ = member.readBit;
        out.writeBit_ = member.writeBit;
        out.flags_ = flags;
        out.rootFieldFlags_ = rootFlags;
    }
};

namespace {

Result<void> Fail(ValueLocation& out, PropertyPathFailure* failure, ErrorCode code,
                  PropertyPathError reason, usize step) noexcept {
    ValueLocationBuilder::Reset(out);
    if (failure != nullptr) {
        failure->reason = reason;
        failure->step = step;
        failure->offset = 0;
    }

    return Result<void>::Failure(code);
}

bool IsArrayKind(ValueKind kind) noexcept {
    return kind == ValueKind::Array || kind == ValueKind::StaticArray;
}

} // namespace

Result<void> ResolveValueLocation(TypeRegistry& types, const TypeLease& root, PropertyPath path,
                                  Span<const TypeId> instancedTypes, ValueLocation& out,
                                  PropertyPathFailure* failure) noexcept {
    ValueLocationBuilder::Reset(out);
    if (failure != nullptr) {
        *failure = PropertyPathFailure{};
    }

    if (!root.IsValid() || root.Kind() != TypeKind::Struct) {
        return Fail(out, failure, ErrorCode::TypeMismatch, PropertyPathError::NotStruct, 0);
    }

    const usize stepCount = path.steps.Size();
    if (stepCount > MaxPropertyPathSteps) {
        return Fail(out, failure, ErrorCode::InvalidArgument, PropertyPathError::TooDeep,
                    MaxPropertyPathSteps);
    }

    if (instancedTypes.Size() != 0 && instancedTypes.Size() != stepCount) {
        return Fail(out, failure, ErrorCode::InvalidArgument, PropertyPathError::None, 0);
    }

    if (stepCount == 0) {
        ValueLocationBuilder::SetWhole(out, root);
        return Result<void>::Success();
    }

    StructView view = root.Struct();
    uint32 flags = 0;
    uint32 rootFlags = 0;
    for (usize index = 0; index < stepCount; ++index) {
        const PathStep& step = path.steps[index];
        const bool last = index + 1 == stepCount;
        if (step.selector == PathSelector::Key) {
            return Fail(out, failure, ErrorCode::Unsupported, PropertyPathError::NotKeyed, index);
        }

        if (!IsCanonicalPathStep(step)) {
            return Fail(out, failure, ErrorCode::InvalidArgument, PropertyPathError::Syntax, index);
        }

        const usize fieldIndex = view.FieldIndex(step.fieldId);
        if (fieldIndex == StructView::NoField) {
            return Fail(out, failure, ErrorCode::NotFound, PropertyPathError::UnknownField, index);
        }

        const FieldSchema& field = view.Schema().fields[fieldIndex];
        const RuntimeStructFieldOps& member = view.FieldOps(fieldIndex);
        if (index == 0) {
            rootFlags = field.flags;
            flags = field.flags;
        } else {
            flags = PropagateFieldFlags(flags, field.flags);
        }

        // bit 멤버는 주소가 없다: 끝 값으로만 받는다(안으로 내려가거나 원소를 고를 값이 아니다).
        if (member.readBit != nullptr && member.writeBit != nullptr) {
            if (step.selector != PathSelector::None) {
                return Fail(out, failure, ErrorCode::TypeMismatch, PropertyPathError::NotArray,
                            index);
            }

            if (!last) {
                return Fail(out, failure, ErrorCode::TypeMismatch, PropertyPathError::NotStruct,
                            index + 1);
            }

            ValueLocationBuilder::SetBit(out, member, flags, rootFlags);
            return Result<void>::Success();
        }

        if (member.address == nullptr) {
            return Fail(out, failure, ErrorCode::Unsupported, PropertyPathError::NoPathAccess,
                        index);
        }

        ValueLocationStep memberStep;
        memberStep.kind = ValueLocationStepKind::Member;
        memberStep.member = member.address;
        ValueLocationBuilder::Push(out, memberStep);

        // 이 단계가 고른 값의 형식이다(원소 단계면 원소).
        ValueType value = field.value;
        const RuntimeValueOps* ops = member.value;
        bool element = false;
        if (step.selector == PathSelector::Index) {
            if (!IsArrayKind(field.value.kind)) {
                return Fail(out, failure, ErrorCode::TypeMismatch, PropertyPathError::NotArray,
                            index);
            }

            const bool fixed = field.value.kind == ValueKind::StaticArray;
            if (fixed && step.index >= field.maxElements) {
                return Fail(out, failure, ErrorCode::InvalidArgument,
                            PropertyPathError::IndexOutOfRange, index);
            }

            if (member.element == nullptr) {
                return Fail(out, failure, ErrorCode::Unsupported, PropertyPathError::NoPathAccess,
                            index);
            }

            ValueLocationStep elementStep;
            elementStep.kind =
                fixed ? ValueLocationStepKind::StaticElement : ValueLocationStepKind::ArrayElement;
            elementStep.index = step.index;
            elementStep.element = member.element;
            ValueLocationBuilder::Push(out, elementStep);
            value = field.element;
            ops = member.elementValue;
            element = true;
        }

        if (last) {
            ValueLocationBuilder::SetEnd(out, value, element ? nullptr : &field, member, ops, flags,
                                         rootFlags);
            return Result<void>::Success();
        }

        // 다음 단계로 내려간다: struct 값은 멤버(원소) struct view, InstancedStruct는 담긴 형식.
        if (value.kind == ValueKind::Struct) {
            view = view.FieldStruct(fieldIndex);
            if (view.IsEmpty()) {
                return Fail(out, failure, ErrorCode::TypeMismatch, PropertyPathError::NotStruct,
                            index + 1);
            }

            continue;
        }

        if (value.kind != ValueKind::InstancedStruct) {
            return Fail(out, failure, ErrorCode::TypeMismatch, PropertyPathError::NotStruct,
                        index + 1);
        }

        const TypeId contentType = instancedTypes.Size() != 0 ? instancedTypes[index] : TypeId{};
        if (contentType == TypeId{}) {
            return Fail(out, failure, ErrorCode::NotFound, PropertyPathError::InstancedEmpty,
                        index);
        }

        if (member.instancedContent == nullptr) {
            return Fail(out, failure, ErrorCode::Unsupported, PropertyPathError::NoPathAccess,
                        index);
        }

        auto content = types.AcquireValueType(contentType, TypeKind::Struct);
        if (!content) {
            return Fail(out, failure, content.Error(), PropertyPathError::NotStruct, index);
        }

        // InstancedStruct<Base>의 Base(스키마 value.type — 원소면 element.type, void면 빈 값)
        // 파생만 담긴다.
        // 담을 수 없는 struct(강한 참조·InstancedStruct·Required 등)는 실행 중 늘 비므로 받지
        // 않는다.
        if ((value.type != TypeId{} && !content.Value().IsA(value.type)) ||
            !detail::CheckInstancedStructContent(content.Value().Struct())) {
            return Fail(out, failure, ErrorCode::TypeMismatch,
                        PropertyPathError::StaticTypeMismatch, index);
        }

        ValueLocationStep instancedStep;
        instancedStep.kind = ValueLocationStepKind::Instanced;
        instancedStep.instanced = member.instancedContent;
        instancedStep.instancedType = contentType;
        ValueLocationBuilder::Push(out, instancedStep);
        view = content.Value().Struct();
        ValueLocationBuilder::HoldLease(out, Move(content.Value()));
    }

    // 반복은 마지막 단계(last 갈래)에서 늘 돌아온다 — 단계가 하나 이상이다.
    return Fail(out, failure, ErrorCode::InvalidArgument, PropertyPathError::None, stepCount);
}

void* ResolveValueSteps(Span<const ValueLocationStep> steps, void* base,
                        ValueLocationMiss* miss) noexcept {
    void* current = base;
    for (usize index = 0; index < steps.Size(); ++index) {
        const ValueLocationStep& step = steps[index];
        switch (step.kind) {
        case ValueLocationStepKind::Member:
            current = step.member(current);
            break;
        case ValueLocationStepKind::StaticElement:
            current = step.element(current, step.index);
            break;
        case ValueLocationStepKind::ArrayElement:
            current = step.element(current, step.index);
            if (current == nullptr) {
                if (miss != nullptr) {
                    *miss = ValueLocationMiss{ValueLocationMissReason::ArrayIndexOutOfRange, index};
                }

                return nullptr;
            }

            break;
        case ValueLocationStepKind::Instanced: {
            const TypeLease* type = nullptr;
            void* content = step.instanced(current, type);
            // 파생 형식이 담겼으면 단계 형식(리플렉션 base) 하위 객체로 옮긴다 — 사슬에 없으면
            // null.
            if (content != nullptr && type->Id() != step.instancedType) {
                const auto toBase = type->StructOps().reflectedBase;
                content = toBase != nullptr ? toBase(content, step.instancedType) : nullptr;
            }

            if (content == nullptr) {
                if (miss != nullptr) {
                    *miss =
                        ValueLocationMiss{ValueLocationMissReason::InstancedTypeMismatch, index};
                }

                return nullptr;
            }

            current = content;
            break;
        }
        }
    }

    return current;
}

} // namespace rocks
