#include <Inspector/InspectorValueEditors.h>

#include "Editors/DefaultValueEditors.h"

#include <CoreTypeBindings/CoreValueTypes.generated.h>
#include <CoreTypeBindings/CoreValueTypes.h>

namespace rocks::editor {

namespace {

// 기본 공장 표다(값 종류 → 공장 — 29장 STD112). Optional 칸은 원본이 짓고(안쪽 칸만 이 표),
// 참조는 ST6b3d다.
struct DefaultEditor {
    ValueKind kind;
    InspectorValueFactory factory;
};

constexpr DefaultEditor DefaultEditors[] = {
    {ValueKind::Bool, &MakeBoolValue},
    {ValueKind::Int8, &MakeNumericValue},
    {ValueKind::Int16, &MakeNumericValue},
    {ValueKind::Int32, &MakeNumericValue},
    {ValueKind::Int64, &MakeNumericValue},
    {ValueKind::UInt8, &MakeNumericValue},
    {ValueKind::UInt16, &MakeNumericValue},
    {ValueKind::UInt32, &MakeNumericValue},
    {ValueKind::UInt64, &MakeNumericValue},
    {ValueKind::Float32, &MakeNumericValue},
    {ValueKind::Float64, &MakeNumericValue},
    {ValueKind::Utf8String, &MakeTextBoxValue},
    {ValueKind::Name, &MakeTextBoxValue},
    {ValueKind::Enum, &MakeEnumValue},
    {ValueKind::Text, &MakeTextValue},
    {ValueKind::Guid, &MakeReadOnlyValue},
    {ValueKind::AssetId, &MakeAssetValue},
    {ValueKind::Digest256, &MakeReadOnlyValue},
    {ValueKind::InstancedStruct, &MakeInstancedStructValue},
    {ValueKind::PropertyBag, &MakePropertyBagValue},
    {ValueKind::ClassReference, &MakeClassValue},
    {ValueKind::ObjectReference, &MakeObjectValue},
    {ValueKind::WeakObjectReference, &MakeObjectValue},
    {ValueKind::SoftObjectReference, &MakeAssetValue},
};

// 기본 struct 공장 표다(Core 값 타입 미러 TypeId → 공장 — 29장 ST6b3a 세부 4). Transform은 머리
// 값 칸이 없고 자식 행이 이 공장을 쓴다(세부 5).
struct DefaultStructEditor {
    TypeId type;
    InspectorValueFactory factory;
};

constexpr DefaultStructEditor DefaultStructEditors[] = {
    {GeneratedType<Vec2>::Id(), &MakeVectorValue},
    {GeneratedType<Vec2d>::Id(), &MakeVectorValue},
    {GeneratedType<Vec3>::Id(), &MakeVectorValue},
    {GeneratedType<Vec3d>::Id(), &MakeVectorValue},
    {GeneratedType<Vec4>::Id(), &MakeVectorValue},
    {GeneratedType<Vec4d>::Id(), &MakeVectorValue},
    {GeneratedType<IntVec2>::Id(), &MakeVectorValue},
    {GeneratedType<IntVec3>::Id(), &MakeVectorValue},
    {GeneratedType<Rotator<float>>::Id(), &MakeRotatorValue},
    {GeneratedType<Rotator<double>>::Id(), &MakeRotatorValue},
    {GeneratedType<Quat>::Id(), &MakeQuatValue},
    {GeneratedType<Quatd>::Id(), &MakeQuatValue},
    {GeneratedType<Color>::Id(), &MakeColorValue},
    {GeneratedType<LinearColor>::Id(), &MakeColorValue},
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

InspectorValueFactory InspectorValueEditors::Find(ValueType type) const noexcept {
    const bool isStruct = type.kind == ValueKind::Struct;
    for (const Entry& entry : entries_) {
        if (entry.kind != type.kind) {
            continue;
        }

        if (!isStruct || entry.type == type.type) {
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

    for (const DefaultStructEditor& entry : DefaultStructEditors) {
        if (auto registered =
                editors.RegisterStruct(entry.type, InspectorDefaultEditorsOwner, entry.factory);
            !registered) {
            return registered;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor
