#pragma once

#include <Core/Move.h>
#include <Object/RuntimeTypeOps.h>
#include <Object/ValueLocation.h>

namespace rocks {

// ValueLocation을 채운다(ResolveValueLocation과 묶음 단계 풀기 ValueLocationBag만 쓴다).
struct ValueLocationBuilder {
    // 내부 값(FieldSchema::element)이 있는 컨테이너 종류다.
    static bool HasContainedValue(ValueKind kind) noexcept {
        return kind == ValueKind::Array || kind == ValueKind::StaticArray ||
               kind == ValueKind::Map || kind == ValueKind::Set || kind == ValueKind::Optional;
    }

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

    // 묶음 멤버(또는 배열 멤버의 원소) 끝 값이다. ops는 칸 안에 주소가 있는 값의 연산이고, slot은
    // 주소가 없는 값의 접근 표다(둘 중 하나만). 묶음 필드에는 용도 플래그가 없다.
    static void SetBagValue(ValueLocation& out, const ValueType& value, const RuntimeValueOps* ops,
                            const ValueSlotAccess* slot) noexcept {
        out.kind_ = value.kind;
        out.targetType_ = value.type;
        out.slotAccess_ = slot;
        out.ops_ = slot != nullptr ? slot->native : ops;
        out.canCopy_ = out.ops_ != nullptr && out.ops_->copy != nullptr;
    }

    // 묶음 멤버의 끝 값에 거기까지 온 경로의 플래그를 준다(root가 묶음이면 0이다).
    static void SetFlags(ValueLocation& out, uint32 flags, uint32 rootFlags) noexcept {
        out.flags_ = flags;
        out.rootFieldFlags_ = rootFlags;
    }

    // 묶음 컨테이너 멤버 통째의 내부 값 정보다(컨테이너가 아니면 아무것도 하지 않는다).
    static void SetBagContainer(ValueLocation& out, const FieldSchema& field,
                                ValueElementAddress element, const RuntimeValueOps* elementOps,
                                const ValueSlotAccess* elementSlot, ValueArrayResize resize,
                                ValueContainerCopy erasedCopy) noexcept {
        if (!HasContainedValue(field.value.kind)) {
            return;
        }

        out.elementKind_ = field.element.kind;
        out.elementTargetType_ = field.element.type;
        out.erasedCopy_ = erasedCopy;
        if (field.value.kind == ValueKind::Array) {
            out.targetType_ = field.element.type;
            out.elementAddress_ = element;
            out.elementOps_ = elementOps;
            out.elementSlotAccess_ = elementSlot;
            out.arrayResize_ = resize;
        }

        if (field.value.kind == ValueKind::Map) {
            out.keyKind_ = field.key.kind;
            out.keyTargetType_ = field.key.type;
        }
    }
};

} // namespace rocks
