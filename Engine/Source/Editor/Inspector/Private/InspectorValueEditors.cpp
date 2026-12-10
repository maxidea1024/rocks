#include <Inspector/InspectorValueEditors.h>

#include "Editors/DefaultValueEditors.h"

namespace rocks::editor {

namespace {

// 기본 공장 표다(값 종류 → 공장 — 29장 STD112). 참조·컨테이너·Optional은 ST6b3이다.
struct DefaultEditor {
    ValueKind kind;
    InspectorValueFactory factory;
};

constexpr DefaultEditor DefaultEditors[] = {
    {ValueKind::Bool, &MakeBoolValue},        {ValueKind::Int8, &MakeNumericValue},
    {ValueKind::Int16, &MakeNumericValue},    {ValueKind::Int32, &MakeNumericValue},
    {ValueKind::Int64, &MakeNumericValue},    {ValueKind::UInt8, &MakeNumericValue},
    {ValueKind::UInt16, &MakeNumericValue},   {ValueKind::UInt32, &MakeNumericValue},
    {ValueKind::UInt64, &MakeNumericValue},   {ValueKind::Float32, &MakeNumericValue},
    {ValueKind::Float64, &MakeNumericValue},  {ValueKind::Utf8String, &MakeTextBoxValue},
    {ValueKind::Name, &MakeTextBoxValue},     {ValueKind::Enum, &MakeEnumValue},
    {ValueKind::Text, &MakeReadOnlyValue},    {ValueKind::Guid, &MakeReadOnlyValue},
    {ValueKind::AssetId, &MakeReadOnlyValue}, {ValueKind::Digest256, &MakeReadOnlyValue},
};

} // namespace

InspectorValueEditors::InspectorValueEditors(Allocator& allocator) noexcept
    : allocator_(allocator), entries_(allocator) {
}

Result<void> InspectorValueEditors::RegisterKind(ValueKind kind, StringView owner,
                                                 InspectorValueFactory factory) noexcept {
    if (kind == ValueKind::Struct || kind == ValueKind::Opaque) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Add(kind, TypeId{}, owner, factory);
}

Result<void> InspectorValueEditors::RegisterStruct(TypeId type, StringView owner,
                                                   InspectorValueFactory factory) noexcept {
    if (type == TypeId{}) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Add(ValueKind::Struct, type, owner, factory);
}

Result<void> InspectorValueEditors::Add(ValueKind kind, TypeId type, StringView owner,
                                        InspectorValueFactory factory) noexcept {
    if (owner.IsEmpty() || factory == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const Entry& entry : entries_) {
        if (entry.kind == kind && entry.type == type) {
            return Result<void>::Failure(ErrorCode::AlreadyRegistered);
        }
    }

    if (entries_.Size() >= InspectorMaxValueEditors) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    Entry entry{.kind = kind, .type = type, .owner = String(allocator_), .factory = factory};
    if (auto named = entry.owner.TryAssign(owner); !named) {
        return named;
    }

    return entries_.TryPushBack(Move(entry));
}

usize InspectorValueEditors::UnregisterOwner(StringView owner) noexcept {
    usize removed = 0;
    for (usize index = entries_.Size(); index > 0; --index) {
        // 범위 안 번호라 실패하지 않는다.
        if (entries_[index - 1].owner.View() == owner && entries_.TryRemoveAt(index - 1)) {
            ++removed;
        }
    }

    return removed;
}

InspectorValueFactory InspectorValueEditors::Find(const FieldSchema& field) const noexcept {
    const bool isStruct = field.value.kind == ValueKind::Struct;
    for (const Entry& entry : entries_) {
        if (entry.kind != field.value.kind) {
            continue;
        }

        if (!isStruct || entry.type == field.value.type) {
            return entry.factory;
        }
    }

    return nullptr;
}

Result<void> RegisterDefaultValueEditors(InspectorValueEditors& editors) noexcept {
    for (const DefaultEditor& entry : DefaultEditors) {
        if (auto registered =
                editors.RegisterKind(entry.kind, InspectorDefaultEditorsOwner, entry.factory);
            !registered) {
            return registered;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor
