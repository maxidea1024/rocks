#include "GraphInternal.h"

namespace rocks::graph_detail {

Result<const RuntimeFieldOps*> FindOps(const TypeLease& type, Guid id, Budget& budget) noexcept {
    const RuntimeFieldOps* found = nullptr;
    for (usize index = 0; index < type.Ops().fields.Size(); ++index) {
        const auto& field = type.Ops().fields[index];
        auto spent = budget.Spend(1);
        if (!spent) {
            return Result<const RuntimeFieldOps*>::Failure(spent.Error());
        }

        if (field.fieldId == id) {
            if (found != nullptr) {
                return Result<const RuntimeFieldOps*>::Failure(ErrorCode::Unsupported);
            }

            found = &field;
        }
    }

    if (found == nullptr || found->encode == nullptr || found->decode == nullptr) {
        return Result<const RuntimeFieldOps*>::Failure(ErrorCode::Unsupported);
    }

    return Result<const RuntimeFieldOps*>::Success(found);
}

Result<void> ValidateLayout(const TypeLease& type, Budget& budget) noexcept {
    const auto& schema = type.Schema();
    const auto& ops = type.Ops();
    // 이벤트 필드는 값으로 저장하지 않고 RuntimeFieldOps도 없다(Docs/Design/EventReflection.ko.md
    // 3.1절 — 바인딩 저장은 EV3a).
    usize eventFields = 0;
    for (const FieldSchema& field : schema.fields) {
        eventFields += IsEventField(field) ? 1 : 0;
    }

    // 조상 배치 선언(native 파생 — RuntimeTypeOps::ancestorFieldLayout)도 저장·복원할 수 있는
    // 배치다(빌린 조상 필드만 쓴다).
    const bool savable = ops.completeFieldLayout || ops.ancestorFieldLayout;
    if (!savable || schema.fields.Size() != ops.fields.Size() + eventFields) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    if (schema.fields.Size() > budget.limits.maxTotalFields) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    for (usize index = 0; index < schema.fields.Size(); ++index) {
        const auto& field = schema.fields[index];
        if (IsEventField(field)) {
            continue;
        }

        // 필드 단위 wire(배열은 원소에 따라 ValueArray·RecordList)가 있어야 한다.
        auto wire = detail::FieldWireType(field, ReferenceWire);
        if (!wire) {
            return Result<void>::Failure(wire.Error());
        }

        // 대상 형식(배열이면 원소)으로 FieldKind·type 규칙과 등록 enum·struct를 확인한다. 배열의
        // value.type은 0이다.
        const ValueType& target = FieldTargetType(field);
        const bool reference = target.kind == ValueKind::ObjectReference;
        const bool typed = ValueKindHasTargetType(target.kind);
        if ((field.value.kind == ValueKind::Array && field.value.type != Guid{}) ||
            (reference && field.kind != FieldKind::ObjectReference) ||
            (!reference && (field.kind != FieldKind::Value || (!typed && target.type != Guid{}))) ||
            (target.kind == ValueKind::Enum && type.FieldEnum(index) == nullptr) ||
            (target.kind == ValueKind::Struct && type.FieldStruct(index).IsEmpty()) ||
            (FieldKeyType(field).kind == ValueKind::Enum && type.FieldKeyEnum(index) == nullptr)) {
            return Result<void>::Failure(ErrorCode::Unsupported);
        }

        // Transient 필드는 저장·복원하지 않으므로 codec을 요구하지 않는다(등록 규칙과 같다).
        // 함수표의 GUID 1:1은 등록이 강제한다.
        if (HasFlag(field.flags, FieldFlags::Transient)) {
            continue;
        }

        auto accessor = FindOps(type, field.id, budget);
        if (!accessor) {
            return Result<void>::Failure(accessor.Error());
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::graph_detail
