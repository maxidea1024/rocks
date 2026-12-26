#include <Object/ValueLocation.h>

#include "PropertyPathInternal.h"
#include "RuntimeValueAccess.h"
#include "ValueLocationBuilder.h"
#include <Core/Move.h>
#include <Object/ExternalFieldOps.h>
#include <Object/InstancedStruct.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyBag.h>
#include <Object/PropertyBagLayout.h>
#include <Object/PropertyBagLayouts.h>
#include <Object/RuntimeTypeOps.h>
#include <Object/TypeRegistry.h>

// 값 자리 풀기 구현이다(Docs/Design/StateTree/07-PropertyBinding.ko.md 7.2절).
namespace rocks {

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

// PropertyBag 값에 담긴 묶음 struct 값이다. 비었거나 배치가 단계를 푼 것이 아니면 nullptr이다.
void* BagContent(void* bagMember, const PropertyBagLayout* layout) noexcept {
    PropertyBag& bag = *static_cast<PropertyBag*>(bagMember);
    return !bag.IsEmpty() && bag.Layout() == layout ? bag.Data() : nullptr;
}

// 런타임 struct 값의 멤버 칸 안 자리다. 상자·struct 저장소는 그 값이 사는 동안 늘 있다(기본
// 이미지의 복사).
void* SlotPartAddress(void* structValue, uint32 member, ValueSlotPart part) noexcept {
    detail::ErasedSlot& slot = detail::ErasedStructSlots(structValue)[member];
    switch (part) {
    case ValueSlotPart::Text:
        return &slot.text;
    case ValueSlotPart::Structure:
        return slot.structure;
    case ValueSlotPart::Slot:
        break;
    }

    return &slot;
}

// view가 묶음(PropertyBag) struct인지다.
bool IsBagStruct(const StructView& view) noexcept {
    return !view.IsEmpty() &&
           (view.Schema().flags & static_cast<uint32>(TypeFlags::PropertyBag)) != 0;
}

// root의 path를 푼다. classField가 있으면 root는 클래스이고, 그것이 첫 단계 필드의 값 자리 표다.
// 그때 단계는 그 필드 값의 주소에서 시작한다.
Result<void> ResolveLocationSteps(TypeRegistry& types, const TypeLease& root,
                                  const detail::RuntimeValueAccess* classField, PropertyPath path,
                                  Span<const TypeId> instancedTypes, ValueLocation& out,
                                  PropertyPathFailure* failure) noexcept {
    ValueLocationBuilder::Reset(out);
    if (failure != nullptr) {
        *failure = PropertyPathFailure{};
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

    StructView view = classField == nullptr ? root.Struct() : StructView{};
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

        const bool ofClass = classField != nullptr && index == 0;
        const usize fieldIndex =
            ofClass ? root.FieldIndex(step.fieldId) : view.FieldIndex(step.fieldId);
        if (fieldIndex == StructView::NoField) {
            return Fail(out, failure, ErrorCode::NotFound, PropertyPathError::UnknownField, index);
        }

        const TypeSchema& schema = ofClass ? root.Schema() : view.Schema();
        const FieldSchema& field = schema.fields[fieldIndex];
        detail::RuntimeValueAccess access;
        // 값까지 온 단계가 있는지다(클래스 필드는 그 값이 시작점이다).
        bool placed = true;
        if (ofClass) {
            access = *classField;
        } else if (const auto* layout = detail::RuntimeStructLayoutOf(view.StructOps());
                   layout != nullptr) {
            // 런타임 struct의 멤버는 생성 주소 함수가 없고 칸에 있다.
            ValueLocationStep slotStep;
            slotStep.kind = ValueLocationStepKind::RuntimeMember;
            slotStep.index = static_cast<uint32>(fieldIndex);
            if (!detail::DescribeRuntimeMember(*layout, fieldIndex, field,
                                               view.FieldEnum(fieldIndex), access,
                                               slotStep.slotPart)) {
                return Fail(out, failure, ErrorCode::Unsupported, PropertyPathError::NoPathAccess,
                            index);
            }

            ValueLocationBuilder::Push(out, slotStep);
        } else {
            access.ops = view.FieldOps(fieldIndex);
            placed = false;
        }

        const RuntimeStructFieldOps& member = access.ops;
        if (index == 0) {
            rootFlags = field.flags;
            flags = field.flags;
        } else if (!IsBagStruct(view)) {
            // 묶음 멤버에는 플래그가 없어 앞 경로의 것이 그대로다.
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

        if (!placed) {
            if (member.address == nullptr) {
                return Fail(out, failure, ErrorCode::Unsupported, PropertyPathError::NoPathAccess,
                            index);
            }

            ValueLocationStep memberStep;
            memberStep.kind = ValueLocationStepKind::Member;
            memberStep.member = member.address;
            ValueLocationBuilder::Push(out, memberStep);
        }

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
            if (element) {
                ValueLocationBuilder::SetSlotAccess(out, access.elementSlot);
            } else {
                ValueLocationBuilder::SetSlotAccess(out, access.slot);
                ValueLocationBuilder::SetErasedContainer(out, access.elementSlot,
                                                         access.erasedCopy);
            }

            return Result<void>::Success();
        }

        // 다음 단계로 내려간다: struct 값은 멤버(원소) struct view, InstancedStruct·PropertyBag은
        // 담긴 형식.
        if (value.kind == ValueKind::Struct) {
            view = ofClass ? root.FieldStruct(fieldIndex) : view.FieldStruct(fieldIndex);
            if (view.IsEmpty()) {
                return Fail(out, failure, ErrorCode::TypeMismatch, PropertyPathError::NotStruct,
                            index + 1);
            }

            continue;
        }

        const bool intoBag = value.kind == ValueKind::PropertyBag;
        if (value.kind != ValueKind::InstancedStruct && !intoBag) {
            return Fail(out, failure, ErrorCode::TypeMismatch, PropertyPathError::NotStruct,
                        index + 1);
        }

        const TypeId contentType = instancedTypes.Size() != 0 ? instancedTypes[index] : TypeId{};
        if (contentType == TypeId{}) {
            return Fail(out, failure, ErrorCode::NotFound, PropertyPathError::InstancedEmpty,
                        index);
        }

        if (intoBag) {
            auto content = types.PropertyBags().AcquireById(contentType);
            if (!content) {
                return Fail(out, failure, content.Error(), PropertyPathError::NotStruct, index);
            }

            ValueLocationStep bagStep;
            bagStep.kind = ValueLocationStepKind::Bag;
            bagStep.bagLayout = PropertyBagLayoutOf(content.Value());
            ValueLocationBuilder::Push(out, bagStep);
            view = content.Value().Struct();
            ValueLocationBuilder::HoldLease(out, Move(content.Value()));
            continue;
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

} // namespace

Result<void> ResolveValueLocation(TypeRegistry& types, const TypeLease& root, PropertyPath path,
                                  Span<const TypeId> instancedTypes, ValueLocation& out,
                                  PropertyPathFailure* failure) noexcept {
    if (!root.IsValid() || root.Kind() != TypeKind::Struct) {
        if (failure != nullptr) {
            *failure = PropertyPathFailure{};
        }

        return Fail(out, failure, ErrorCode::TypeMismatch, PropertyPathError::NotStruct, 0);
    }

    return ResolveLocationSteps(types, root, nullptr, path, instancedTypes, out, failure);
}

Result<void> ResolveObjectValueLocation(ObjectRegistry& registry, const ObjectAccessContext& access,
                                        const TypeLease& classType, PropertyPath path,
                                        Span<const TypeId> instancedTypes, ValueLocation& out,
                                        PropertyPathFailure* failure) noexcept {
    if (failure != nullptr) {
        *failure = PropertyPathFailure{};
    }

    if (!classType.IsValid() || classType.Kind() != TypeKind::Class || path.steps.IsEmpty()) {
        return Fail(out, failure, ErrorCode::TypeMismatch, PropertyPathError::NotStruct, 0);
    }

    const usize field = classType.FieldIndex(path.steps[0].fieldId);
    if (field == TypeLease::NoField) {
        return Fail(out, failure, ErrorCode::NotFound, PropertyPathError::UnknownField, 0);
    }

    detail::RuntimeValueAccess value;
    const RuntimeFieldOps* const ops = classType.FieldOps(field);
    if (ops != nullptr && ops->external != nullptr) {
        // 객체 밖 필드는 값이 객체 안에 없다. 상자 값의 자리를 푼다.
        if (!detail::DescribeBoxValue(*ops->external, classType.Schema().fields[field],
                                      classType.FieldEnum(field), value)) {
            return Fail(out, failure, ErrorCode::Unsupported, PropertyPathError::NoPathAccess, 0);
        }
    } else {
        const auto member = detail::PathRunner::Locate(registry, access, classType, field, nullptr);
        if (!member) {
            return Fail(out, failure, member.Error(), PropertyPathError::NoPathAccess, 0);
        }

        value.ops = *member.Value().ops;
    }

    return ResolveLocationSteps(registry.Types(), classType, &value, path, instancedTypes, out,
                                failure);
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
        case ValueLocationStepKind::RuntimeMember:
            current = SlotPartAddress(current, step.index, step.slotPart);
            break;
        case ValueLocationStepKind::Bag:
            current = BagContent(current, step.bagLayout);
            if (current == nullptr) {
                if (miss != nullptr) {
                    *miss = ValueLocationMiss{ValueLocationMissReason::BagLayoutMismatch, index};
                }

                return nullptr;
            }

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
