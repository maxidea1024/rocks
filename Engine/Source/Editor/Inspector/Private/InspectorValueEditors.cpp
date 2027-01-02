#include <Inspector/InspectorValueEditors.h>

#include "Editors/DefaultValueEditors.h"
#include "InspectorFieldLookup.h"
#include "InspectorLog.h"
#include "InspectorSource.h"

#include <Core/Diagnostics/Log.h>
#include <CoreTypeBindings/CoreValueTypes.generated.h>
#include <CoreTypeBindings/CoreValueTypes.h>
#include <UiCore/Element.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/SoftEntityId.generated.h>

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

// 기본 struct 공장 테이블이다(Core 값 타입 미러 TypeId → 공장 — 29장 ST6b3a 세부 4, 엔티티 참조 —
// ST6d16). Transform은 헤더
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
    {GeneratedType<SoftEntityId>::Id(), &MakeObjectValue},
};

} // namespace

InspectorValueEditors::InspectorValueEditors(Allocator& allocator) noexcept
    : allocator_(allocator), entries_(allocator), platformOwner_(allocator) {
}

Result<void> InspectorValueEditors::RegisterKind(ValueKind kind, StringView owner,
                                                 InspectorValueFactory factory) noexcept {
    if (kind == ValueKind::Struct || kind == ValueKind::Opaque) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Add(kind, TypeId{}, Guid{}, owner, factory);
}

Result<void>
InspectorValueEditors::RegisterStruct(TypeId type, StringView owner, InspectorValueFactory factory,
                                      const InspectorStructCellOptions& options) noexcept {
    if (type == TypeId{}) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Add(ValueKind::Struct, type, Guid{}, owner, factory, options);
}

Result<void>
InspectorValueEditors::RegisterField(const Guid& field, StringView owner,
                                     InspectorValueFactory factory,
                                     Optional<ui::PropertyGridValueWidth> valueWidth) noexcept {
    if (field == Guid{}) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 필드 공장의 종류 칸은 Opaque다(Find는 필드 ID가 있는 항목을 건너뛴다).
    return Add(ValueKind::Opaque, TypeId{}, field, owner, factory, {.valueWidth = valueWidth});
}

Result<void> InspectorValueEditors::Add(ValueKind kind, TypeId type, const Guid& field,
                                        StringView owner, InspectorValueFactory factory,
                                        const InspectorStructCellOptions& structOptions) noexcept {
    if (owner.IsEmpty() || factory == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const Entry& entry : entries_) {
        if (entry.kind == kind && entry.type == type && entry.field == field) {
            return Result<void>::Failure(ErrorCode::AlreadyRegistered);
        }
    }

    if (entries_.Size() >= InspectorMaxValueEditors) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    Entry entry{.kind = kind,
                .type = type,
                .field = field,
                .owner = String(allocator_),
                .factory = factory,
                .structOptions = structOptions};
    if (auto named = entry.owner.TryAssign(owner); !named) {
        return named;
    }

    if (auto pushed = entries_.TryPushBack(Move(entry)); !pushed) {
        return pushed;
    }

    if (field != Guid{}) {
        ++fieldEntries_;
    }

    return Result<void>::Success();
}

usize InspectorValueEditors::UnregisterOwner(StringView owner) noexcept {
    usize removed = 0;
    for (usize index = entries_.Size(); index > 0; --index) {
        // 범위 안 번호라 실패하지 않는다.
        if (entries_[index - 1].owner.View() != owner) {
            continue;
        }

        const bool isField = entries_[index - 1].field != Guid{};
        if (entries_.TryRemoveAt(index - 1)) {
            ++removed;
            fieldEntries_ -= isField ? 1 : 0;
        }
    }

    if (!owner.IsEmpty() && platformOwner_.View() == owner) {
        platformOwner_.Clear();
        platformLister_.Unbind();
    }

    return removed;
}

Result<void> InspectorValueEditors::SetPlatformNames(StringView owner,
                                                     InspectorPlatformLister&& lister) noexcept {
    if (owner.IsEmpty() || !lister.IsBound()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (platformLister_.IsBound()) {
        return Result<void>::Failure(ErrorCode::AlreadyRegistered);
    }

    if (auto named = platformOwner_.TryAssign(owner); !named) {
        return named;
    }

    platformLister_ = Move(lister);
    return Result<void>::Success();
}

bool InspectorValueEditors::HasPlatformNames() const noexcept {
    return platformLister_.IsBound();
}

Result<void> InspectorValueEditors::PlatformNames(Array<String>& out) const noexcept {
    out.Clear();
    if (!platformLister_.IsBound()) {
        if (!warnedPlatforms_) {
            warnedPlatforms_ = true;
            Log::Warning(LogInspector,
                         "The Inspector has no platform name list; platform overrides cannot be "
                         "added");
        }

        return Result<void>::Failure(ErrorCode::NotReady);
    }

    return platformLister_.Execute(out);
}

InspectorValueFactory InspectorValueEditors::Find(ValueType type) const noexcept {
    const bool isStruct = type.kind == ValueKind::Struct;
    for (const Entry& entry : entries_) {
        if (entry.kind != type.kind || entry.field != Guid{}) {
            continue;
        }

        if (!isStruct || entry.type == type.type) {
            return entry.factory;
        }
    }

    return nullptr;
}

InspectorStructCellOptions InspectorValueEditors::StructOptions(TypeId type) const noexcept {
    for (const Entry& entry : entries_) {
        if (entry.kind == ValueKind::Struct && entry.field == Guid{} && entry.type == type) {
            return entry.structOptions;
        }
    }

    return {};
}

InspectorValueFactory InspectorValueEditors::FindField(const Guid& field) const noexcept {
    if (fieldEntries_ == 0 || field == Guid{}) {
        return nullptr;
    }

    for (const Entry& entry : entries_) {
        if (entry.field == field) {
            return entry.factory;
        }
    }

    return nullptr;
}

Optional<ui::PropertyGridValueWidth>
InspectorValueEditors::FieldValueWidth(const Guid& field) const noexcept {
    if (fieldEntries_ == 0 || field == Guid{}) {
        return {};
    }

    for (const Entry& entry : entries_) {
        if (entry.field == field) {
            return entry.structOptions.valueWidth;
        }
    }

    return {};
}

Result<InspectorValueCell> MakeTypeCell(const InspectorValueArgs& args) noexcept {
    const FieldHandle& handle = args.handle;
    const InspectorValueFactory factory =
        handle.source_ != nullptr ? handle.source_->TypeFactory(handle.key_) : nullptr;
    return factory != nullptr ? factory(args)
                              : Result<InspectorValueCell>::Failure(ErrorCode::NotFound);
}

Result<InspectorValueCell> MakeMemberCell(const InspectorValueArgs& args,
                                          StringView member) noexcept {
    auto element = args.handle.Child(member).MakeCell(args.allocator);
    if (!element) {
        return Result<InspectorValueCell>::Failure(element.Error());
    }

    // 다시 보이기는 멤버 행의 칸으로 이미 등록됐다.
    return Result<InspectorValueCell>::Success(
        InspectorValueCell{.element = Move(element.Value())});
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

    const TypeSchema& scene = GeneratedType<SceneComponent>::Schema();
    const usize mobility = FindFieldByToolName(scene, SceneComponent::MobilityFieldName);
    if (mobility == TypeLease::NoField) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return editors.RegisterField(scene.fields[mobility].id, InspectorDefaultEditorsOwner,
                                 &MakeMobilityValue);
}

} // namespace rocks::editor
