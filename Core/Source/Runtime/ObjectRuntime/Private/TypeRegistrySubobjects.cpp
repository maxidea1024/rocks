#include "TypeRegistrySubobjects.h"

#include <Base/PlacementNew.h>

// 선언 subobject 표의 등록 검사·복사다(Docs/Design/Prefab 10.2절). TypeRegistry::Register가 잠금
// 밖에서 ValidateSubobjectList로 모양을, 잠금 안에서 InheritsSubobjectShape와 형 교체
// 사슬(Register)로 base 표를 보고, 레코드를 채울 때 CopySubobjects를 부른다.
namespace rocks::detail {

namespace {

constexpr usize AlignSubobjectOffset(usize value, usize alignment) noexcept {
    return (value + alignment - 1) & ~(alignment - 1);
}

// 선언 subobject 소유 필드에 둘 수 없는 flag다(Transient·EditorOnly·Required·Notify — 정체성은
// graph 노드 종류가 정하고 생성은 instancing이 한다).
constexpr uint32 ForbiddenSubobjectFieldFlags =
    static_cast<uint32>(FieldFlags::Transient) | static_cast<uint32>(FieldFlags::EditorOnly) |
    static_cast<uint32>(FieldFlags::Required) | static_cast<uint32>(FieldFlags::Notify);

const FieldSchema* FindField(Span<const FieldSchema> fields, Guid id) noexcept {
    for (const FieldSchema& field : fields) {
        if (field.id == id) {
            return &field;
        }
    }

    return nullptr;
}

bool IsSingleObjectReference(const FieldSchema& field) noexcept {
    return field.kind == FieldKind::ObjectReference &&
           field.value.kind == ValueKind::ObjectReference;
}

bool IsObjectReferenceArray(const FieldSchema& field) noexcept {
    return field.kind == FieldKind::ObjectReference && field.value.kind == ValueKind::Array &&
           field.element.kind == ValueKind::ObjectReference;
}

// 소유 구조 지정자가 가리킬 수 없는 필드다(EditorOnly는 에디터 데이터 없는 빌드에서 빠진다).
bool IsEditorOnlyField(const FieldSchema& field) noexcept {
    return HasFlag(field.flags, FieldFlags::EditorOnly);
}

bool IsWeakObjectReference(const FieldSchema& field) noexcept {
    return field.value.kind == ValueKind::WeakObjectReference;
}

// 형을 뺀 항목 모양(ID·부착 부모·플래그)이 같은지다.
bool SameSubobjectShape(const SubobjectSchema& left, const SubobjectSchema& right) noexcept {
    return left.id == right.id && left.attachParent == right.attachParent &&
           left.flags == right.flags;
}

} // namespace

usize SubobjectBlockLayout::Place(usize offset) noexcept {
    schemaOffset = AlignSubobjectOffset(offset, alignof(SubobjectSchema));
    opsOffset = AlignSubobjectOffset(schemaOffset + count * sizeof(SubobjectSchema),
                                     alignof(RuntimeSubobjectOps));
    typesOffset =
        AlignSubobjectOffset(opsOffset + count * sizeof(RuntimeSubobjectOps), alignof(void*));
    return typesOffset + count * sizeof(void*);
}

Result<SubobjectBlockLayout> ValidateSubobjectList(const TypeSchema& schema,
                                                   const RuntimeTypeOps& ops) noexcept {
    SubobjectBlockLayout layout;
    layout.count = schema.subobjects.Size();
    if (layout.count > MaxClassSubobjects) {
        return Result<SubobjectBlockLayout>::Failure(ErrorCode::CapacityExceeded);
    }

    if (ops.subobjects.Size() != layout.count) {
        return Result<SubobjectBlockLayout>::Failure(ErrorCode::InvalidArgument);
    }

    // 소유 구조 클래스 지정자는 이 클래스(상속 포함) 필드를 가리키고 종류가 맞아야 한다.
    const FieldSchema* list = nullptr;
    const FieldSchema* root = nullptr;
    if (schema.subobjectListField != Guid{}) {
        list = FindField(schema.fields, schema.subobjectListField);
        if (list == nullptr || !IsObjectReferenceArray(*list) || IsEditorOnlyField(*list)) {
            return Result<SubobjectBlockLayout>::Failure(ErrorCode::InvalidArgument);
        }
    }

    if (schema.subobjectRootField != Guid{}) {
        root = FindField(schema.fields, schema.subobjectRootField);
        if (root == nullptr || !IsSingleObjectReference(*root) || IsEditorOnlyField(*root)) {
            return Result<SubobjectBlockLayout>::Failure(ErrorCode::InvalidArgument);
        }
    }

    if (schema.subobjectAttachField != Guid{}) {
        const FieldSchema* attach = FindField(schema.fields, schema.subobjectAttachField);
        if (attach == nullptr || !IsWeakObjectReference(*attach) || IsEditorOnlyField(*attach)) {
            return Result<SubobjectBlockLayout>::Failure(ErrorCode::InvalidArgument);
        }
    }

    // 지정자 필드 접근자는 지정자가 있는 타입에만 있다(선언 클래스가 싣는다 — 상속한 지정자면
    // 없다).
    if ((ops.subobjectListAccess != nullptr && schema.subobjectListField == Guid{}) ||
        (ops.subobjectRootAccess != nullptr && schema.subobjectRootField == Guid{}) ||
        (ops.subobjectAttachAccess != nullptr && schema.subobjectAttachField == Guid{})) {
        return Result<SubobjectBlockLayout>::Failure(ErrorCode::InvalidArgument);
    }

    if (layout.count != 0 && list == nullptr) {
        return Result<SubobjectBlockLayout>::Failure(ErrorCode::InvalidArgument);
    }

    usize roots = 0;
    for (usize index = 0; index < layout.count; ++index) {
        const SubobjectSchema& entry = schema.subobjects[index];
        const RuntimeSubobjectOps& entryOps = ops.subobjects[index];
        const bool rootEntry = (entry.flags & static_cast<uint32>(SubobjectFlags::Root)) != 0;
        // 소유 필드는 생성 접근자 또는 런타임 참조 칸 중 정확히 하나다(XF-D36).
        const bool slotField = entryOps.referenceSlot != NoReferenceSlot;
        if (entry.id == Guid{} || entry.type == TypeId{} || entryOps.id != entry.id ||
            (entryOps.field == nullptr) != slotField ||
            (slotField && entryOps.referenceSlot >= ops.referenceSlotCount) ||
            (entry.flags & ~KnownSubobjectFlags) != 0 || entry.attachParent < -1 ||
            entry.attachParent >= static_cast<int32>(index) ||
            (rootEntry && (root == nullptr || entry.attachParent != -1))) {
            return Result<SubobjectBlockLayout>::Failure(ErrorCode::InvalidArgument);
        }

        roots += rootEntry ? 1 : 0;
        const FieldSchema* field = FindField(schema.fields, entry.id);
        // 표 타입과 소유 필드 T의 관계는 base 표를 아는 잠금 안에서 본다(자기 항목은 T 그 자체,
        // 상속 항목은 base 항목 형 또는 그 파생 — OwnSubobjectTypesMatchFields·Prefab 16.40절).
        if (field == nullptr || !IsSingleObjectReference(*field) || field == list ||
            field == root || !HasFlag(field->flags, FieldFlags::ReadOnly) ||
            (field->flags & ForbiddenSubobjectFieldFlags) != 0) {
            return Result<SubobjectBlockLayout>::Failure(ErrorCode::InvalidArgument);
        }

        // 칸 소유 필드는 그 필드 함수표가 같은 칸이어야 한다(칸 필드 함수표 — XF-D35).
        if (slotField) {
            bool sameSlot = false;
            for (const RuntimeFieldOps& fieldOps : ops.fields) {
                if (fieldOps.fieldId == entry.id) {
                    sameSlot = fieldOps.referenceSlot == entryOps.referenceSlot;
                    break;
                }
            }

            if (!sameSlot) {
                return Result<SubobjectBlockLayout>::Failure(ErrorCode::InvalidArgument);
            }
        }

        for (usize previous = 0; previous < index; ++previous) {
            if (schema.subobjects[previous].id == entry.id) {
                return Result<SubobjectBlockLayout>::Failure(ErrorCode::AlreadyExists);
            }
        }
    }

    if (roots > 1) {
        return Result<SubobjectBlockLayout>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<SubobjectBlockLayout>::Success(layout);
}

bool InheritsSubobjectShape(const TypeSchema& base, const TypeSchema& derived) noexcept {
    const auto inherits = [](Guid baseValue, Guid derivedValue) noexcept {
        return baseValue == Guid{} || baseValue == derivedValue;
    };
    if (!inherits(base.subobjectListField, derived.subobjectListField) ||
        !inherits(base.subobjectRootField, derived.subobjectRootField) ||
        !inherits(base.subobjectAttachField, derived.subobjectAttachField) ||
        base.subobjects.Size() > derived.subobjects.Size()) {
        return false;
    }

    for (usize index = 0; index < base.subobjects.Size(); ++index) {
        if (!SameSubobjectShape(base.subobjects[index], derived.subobjects[index])) {
            return false;
        }
    }

    return true;
}

bool OwnSubobjectTypesMatchFields(const TypeSchema& schema, usize inheritedCount) noexcept {
    for (usize index = inheritedCount; index < schema.subobjects.Size(); ++index) {
        const FieldSchema* field = FindField(schema.fields, schema.subobjects[index].id);
        if (field == nullptr || field->value.type != schema.subobjects[index].type) {
            return false;
        }
    }

    return true;
}

bool InheritsSubobjects(const TypeSchema& base, const TypeSchema& derived) noexcept {
    if (!InheritsSubobjectShape(base, derived)) {
        return false;
    }

    for (usize index = 0; index < base.subobjects.Size(); ++index) {
        if (base.subobjects[index].type != derived.subobjects[index].type) {
            return false;
        }
    }

    return true;
}

void CopySubobjects(const SubobjectBlockLayout& layout, uint8* block, const TypeSchema& schema,
                    const RuntimeTypeOps& ops, Span<const SubobjectSchema>& subobjects,
                    Span<const RuntimeSubobjectOps>& subobjectOps) noexcept {
    auto* copiedSchema = reinterpret_cast<SubobjectSchema*>(block + layout.schemaOffset);
    auto* copiedOps = reinterpret_cast<RuntimeSubobjectOps*>(block + layout.opsOffset);
    for (usize index = 0; index < layout.count; ++index) {
        ::new (copiedSchema + index) SubobjectSchema(schema.subobjects[index]);
        ::new (copiedOps + index) RuntimeSubobjectOps(ops.subobjects[index]);
    }

    subobjects = {copiedSchema, layout.count};
    subobjectOps = {copiedOps, layout.count};
}

} // namespace rocks::detail
