#include <Object/ConstructionContext.h>
#include <Object/GeneratedFieldCodec.h>
#include <Object/ObjectRegistry.h>
#include <Object/RuntimeTypeOps.h>
#include <Object/TypeLease.h>

// 런타임 참조 칸 필드 함수표다(Docs/Design/ExternalFieldStorage.ko.md XF-D35). 칸은 객체 저장소
// 꼬리의 ObjectRef<Object>이고(XF-D33), 주소는 객체 타입 lease가 준다(TypeLease::ReferenceSlot).
namespace rocks {

namespace {

static_assert(IsStandardLayoutV<ObjectRef<Object>> &&
                  sizeof(ObjectRef<Object>) == detail::ReferenceSlotSize &&
                  alignof(ObjectRef<Object>) == detail::ReferenceSlotAlignment,
              "A runtime reference slot holds one ObjectRef<Object>");

// 칸 주소를 ObjectRef<Object>로 본다(생성이 칸마다 ObjectRef<Object>를 만들었다 — Registry 생성).
ObjectRef<Object>& SlotRef(ObjectHandle* slot) noexcept {
    return *reinterpret_cast<ObjectRef<Object>*>(slot);
}

// 칸 필드의 스키마 기대 대상 타입이다(없으면 TypeId{} — 등록이 필드를 보장한다).
TypeId ExpectedTarget(const TypeLease& type, Guid fieldId) noexcept {
    for (const FieldSchema& field : type.Schema().fields) {
        if (field.id == fieldId) {
            return field.value.type;
        }
    }

    return TypeId{};
}

Result<void> ReadSlot(const RuntimeFieldOps& self, ObjectRegistry& registry,
                      const ObjectAccessContext& access, ObjectHandle handle,
                      FieldValue& out) noexcept {
    auto borrow = registry.Resolve<Object>(access, handle);
    if (!borrow) {
        return Result<void>::Failure(borrow.Error());
    }

    auto object = borrow.Value().Get();
    if (!object) {
        return Result<void>::Failure(object.Error());
    }

    auto type = object.Value()->TryGetType();
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    const ObjectHandle* slot = type.Value().ReferenceSlot(*object.Value(), self.referenceSlot);
    if (slot == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    out.kind = ValueKind::ObjectReference;
    out.present = true;
    out.reference = *slot;
    return Result<void>::Success();
}

Result<void> ReadSlotStaged(const RuntimeFieldOps& self, ConstructionContext& construction,
                            ObjectHandle handle, FieldValue& out) noexcept {
    auto object = construction.Get<Object>(handle);
    if (!object) {
        return Result<void>::Failure(object.Error());
    }

    auto type = construction.AcquireType(handle);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    const ObjectHandle* slot = type.Value().ReferenceSlot(*object.Value(), self.referenceSlot);
    if (slot == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    out.kind = ValueKind::ObjectReference;
    out.present = true;
    out.reference = *slot;
    return Result<void>::Success();
}

Result<void> WriteSlotStaged(const RuntimeFieldOps& self, ConstructionContext& construction,
                             ObjectHandle handle, const FieldValue& value) noexcept {
    if (value.kind != ValueKind::ObjectReference) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    auto object = construction.GetForWrite<Object>(handle);
    if (!object) {
        return Result<void>::Failure(object.Error());
    }

    auto type = construction.AcquireType(handle);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    ObjectHandle* slot = type.Value().ReferenceSlot(*object.Value(), self.referenceSlot);
    if (slot == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 정적 대상 타입이 없으므로(ObjectRef<Object>) 스키마 기대 타입의 파생인지 TypeId로 본다
    // (interface 기대는 구현 표 — ScriptRuntime 09-EI2f10 f10-D3).
    // present가 거짓인 값(Record의 null 참조 — 파괴된 선언 subobject를 저장한 것, Prefab 10.4절)과
    // 비정규 null은 null이다(생성 ObjectRef 필드와 같은 규칙).
    const ObjectHandle target =
        !value.present || value.reference.IsNull() ? ObjectHandle{} : value.reference;
    const TypeId expected = ExpectedTarget(type.Value(), self.fieldId);
    if (!target.IsNull() && expected != TypeId{}) {
        auto targetType = construction.AcquireType(target);
        if (!targetType) {
            return Result<void>::Failure(targetType.Error());
        }

        if (!targetType.Value().IsA(expected) && !targetType.Value().Implements(expected)) {
            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }
    }

    return construction.SetReference(handle, SlotRef(slot), target);
}

// 칸 필드 encode다. 원본 모드(클래스 기본값 레코드의 Registry 밖 임시 인스턴스 — Docs/Design/
// ScriptRuntime/28-EI6-Plan.ko.md 32.57절 c5b3-D2)는 null 참조를 쓴다: 임시 인스턴스의 칸은 생성이
// null로 채우고 기록 모드 쓰기(PathTarget::Raw)는 참조를 쓰지 못한다. 그 밖은 범용 encode다.
Result<uint32> EncodeSlot(const RuntimeFieldOps& self, ObjectRegistry* registry,
                          const ObjectAccessContext& access, ObjectHandle handle,
                          ArchiveWriter& out, FieldEncodeContext& context) noexcept {
    if (context.RawSource() == nullptr) {
        return detail::EncodeThroughFieldValue(self, registry, access, handle, out, context);
    }

    FieldValue value(context.Scratch());
    value.kind = ValueKind::ObjectReference;
    value.present = true;
    value.reference = ObjectHandle{};
    return detail::EncodeFieldWire(out, context, value, StringView{}, nullptr);
}

} // namespace

RuntimeFieldOps MakeReferenceSlotFieldOps(Guid fieldId, uint32 slot) noexcept {
    RuntimeFieldOps ops;
    ops.fieldId = fieldId;
    ops.referenceSlot = slot;
    ops.read = &ReadSlot;
    // 게시 객체 쓰기 callback은 칸 번호(self)를 받지 못한다. 칸 필드는 ReadOnly만 등록되어
    // FieldWriteOperation이 callback 전에 Unsupported로 끝낸다(XF-D35) — 이 callback은 그 계약의
    // 안전장치다.
    ops.write = [](ObjectRegistry&, const ObjectAccessContext&, ObjectHandle,
                   const FieldValue&) noexcept -> Result<void> {
        return Result<void>::Failure(ErrorCode::Unsupported);
    };
    ops.writeStaged = &WriteSlotStaged;
    ops.readStaged = &ReadSlotStaged;
    ops.encode = &EncodeSlot;
    ops.decode = &detail::DecodeThroughFieldValue;
    return ops;
}

} // namespace rocks
