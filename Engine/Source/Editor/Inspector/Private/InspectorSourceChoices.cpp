#include "InspectorSource.h"

#include "InspectorBuilder.h"

#include <Meta/EditorMetadata.h>
#include <Object/InstancedStruct.h>
#include <Object/TypeRegistry.h>

// 형 고르기 후보다(Docs/Design/RocksStrata 29장 ST6b3c 세부 4·ST6b3d 세부 3 — InstancedStruct에
// 담을 struct, ClassRef 클래스, EditorMetadata 2.6절 필터).
namespace rocks::editor {

namespace {

// 후보 순서다(표시 이름 byte 순, 같으면 TypeId 순 — 결정적).
bool TypeChoiceBefore(const InspectorTypeChoice& left, const InspectorTypeChoice& right) noexcept {
    const int order = StringView::CompareBytes(left.displayName.View(), right.displayName.View());
    if (order != 0) {
        return order < 0;
    }

    return left.type.high != right.type.high ? left.type.high < right.type.high
                                             : left.type.low < right.type.low;
}

// candidate가 필터 타입 filter를 만족하는지다(그 타입이나 파생, 클래스면 interface 구현도 —
// EditorMetadata 2.6절).
bool MatchesFilter(const TypeLease& candidate, TypeId filter) noexcept {
    if (candidate.IsA(filter)) {
        return true;
    }

    return candidate.Kind() == TypeKind::Class && candidate.Implements(filter);
}

// 필드 메타 AllowedTypes(있으면 하나라도)·ExcludedTypes(하나도 아님)·MustImplement를 지키는지다.
bool PassesFilters(const FieldEditorMeta* meta, const TypeLease& candidate) noexcept {
    if (meta == nullptr) {
        return true;
    }

    if (!meta->allowedTypes.IsEmpty()) {
        bool allowed = false;
        for (const Guid& type : meta->allowedTypes) {
            allowed = allowed || MatchesFilter(candidate, type);
        }

        if (!allowed) {
            return false;
        }
    }

    for (const Guid& type : meta->excludedTypes) {
        if (MatchesFilter(candidate, type)) {
            return false;
        }
    }

    return meta->mustImplement == Guid{} ||
           (candidate.Kind() == TypeKind::Class && candidate.Implements(meta->mustImplement));
}

// 클래스 후보 표지 조건이다(Abstract는 AllowAbstract일 때만, Deprecated·HiddenInPicker는 빠진다 —
// UE Class Viewer).
bool PickableClass(const FieldEditorMeta* meta, const TypeLease& candidate) noexcept {
    const TypeSchema& schema = candidate.Schema();
    if (HasFlag(schema.flags, TypeFlags::Deprecated)) {
        return false;
    }

    if (schema.editor != nullptr && HasFlag(schema.editor->flags, TypeEditFlags::HiddenInPicker)) {
        return false;
    }

    const bool allowAbstract =
        meta != nullptr && HasFlag(meta->flags, FieldEditFlags::AllowAbstract);
    return allowAbstract || !HasFlag(schema.flags, TypeFlags::Abstract);
}

} // namespace

Result<void> InspectorSource::StructChoices(uint64 key,
                                            Array<InspectorTypeChoice>& out) const noexcept {
    return TypeChoices(key, ValueKind::InstancedStruct, out);
}

Result<void> InspectorSource::ClassChoices(uint64 key,
                                           Array<InspectorTypeChoice>& out) const noexcept {
    return TypeChoices(key, ValueKind::ClassReference, out);
}

Result<void> InspectorSource::TypeChoices(uint64 key, ValueKind kind,
                                          Array<InspectorTypeChoice>& out) const noexcept {
    const InspectorNode* node = table_.Find(key);
    if (node == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    // InstancedStruct는 Instanced 마디, ClassRef는 행 값 형식(필드·원소·Map 값)으로 본다.
    const bool instanced = kind == ValueKind::InstancedStruct;
    if (instanced ? node->kind != InspectorNodeKind::Instanced
                  : node->value.kind != ValueKind::ClassReference) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    out.Clear();
    TypeRegistry& types = Registry().Types();
    Array<TypeVersionEntry> listed(allocator_);
    if (auto got = types.ListTypeVersions(listed); !got) {
        return got;
    }

    const TypeKind wanted = instanced ? TypeKind::Struct : TypeKind::Class;
    const TypeId base = node->value.type;
    const FieldEditorMeta* meta = node->field != nullptr ? node->field->editor : nullptr;
    for (const TypeVersionEntry& entry : listed) {
        if (entry.kind != wanted) {
            continue;
        }

        auto lease = instanced ? types.AcquireValueType(entry.type, TypeKind::Struct)
                               : types.Acquire(entry.type);
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        const TypeLease& candidate = lease.Value();
        if (base != TypeId{} && !candidate.IsA(base)) {
            continue;
        }

        // struct는 담을 수 있어야 하고(UE SInstancedStructPicker), 클래스는 고르기 표지를 본다.
        const bool usable =
            instanced ? rocks::detail::CheckInstancedStructContent(candidate.Struct()).IsOk()
                      : PickableClass(meta, candidate);
        if (!usable || !PassesFilters(meta, candidate)) {
            continue;
        }

        InspectorTypeChoice choice(out.GetAllocator());
        choice.type = entry.type;
        if (auto named = TypeDisplayName(candidate.Schema(), choice.displayName); !named) {
            return named;
        }

        if (auto pushed = out.TryPushBack(Move(choice)); !pushed) {
            return pushed;
        }
    }

    out.Sort(&TypeChoiceBefore);
    return Result<void>::Success();
}

} // namespace rocks::editor
