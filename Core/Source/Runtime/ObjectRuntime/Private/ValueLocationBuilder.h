#pragma once

#include <Core/Move.h>
#include <Object/RuntimeTypeOps.h>
#include <Object/ValueLocation.h>

namespace rocks {

// ValueLocation을 채운다(ResolveValueLocation만 쓴다).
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

    // C++ 형식 주소가 없는 끝 값의 접근 표다(null이면 아무것도 하지 않는다).
    static void SetSlotAccess(ValueLocation& out, const ValueSlotAccess* slot) noexcept {
        if (slot == nullptr) {
            return;
        }

        out.slotAccess_ = slot;
        out.ops_ = slot->native;
        out.canCopy_ = out.ops_ != nullptr && out.ops_->copy != nullptr;
    }

    // 형식 지움 컨테이너 통째의 원소 접근 표와 복사다(그 밖은 둘 다 null).
    static void SetErasedContainer(ValueLocation& out, const ValueSlotAccess* elementSlot,
                                   ValueContainerCopy copy) noexcept {
        out.elementSlotAccess_ = elementSlot;
        out.erasedCopy_ = copy;
    }
};

} // namespace rocks
