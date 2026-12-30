#include "ExtensionObjectName.h"
#include <UiWidget/Core/WidgetAsset.h>
#include <UiWidget/Core/WidgetAsset.generated.h>
#include <UiWidget/Extensions/WidgetAssetExtension.generated.h>

namespace rocks::ui {

namespace {

// 도구 이름이 없는 확장 자료 타입의 기본 객체 이름이다.
constexpr StringView DefaultAssetExtensionName = "AssetExtension";

} // namespace

Result<RootRef<WidgetAssetExtension>> WidgetAsset::CreateExtension(ObjectRegistry& objects,
                                                                   TypeId type) noexcept {
    auto lease = objects.Types().Acquire(type);
    if (!lease) {
        return Result<RootRef<WidgetAssetExtension>>::Failure(lease.Error());
    }

    if (!lease.Value().IsA(GeneratedType<WidgetAssetExtension>::Id())) {
        return Result<RootRef<WidgetAssetExtension>>::Failure(ErrorCode::TypeMismatch);
    }

    if (!FindExtension(objects, type).IsNull()) {
        return Result<RootRef<WidgetAssetExtension>>::Failure(ErrorCode::AlreadyExists);
    }

    const auto toolName = lease.Value().Schema().toolName;
    const StringView base = toolName.IsEmpty() ? DefaultAssetExtensionName
                                               : StringView(toolName.Data(), toolName.Size());
    StringBuilder<> name(objects.ObjectAllocator());
    if (auto named = FindFreeChildName(objects, Handle(), base, name); !named) {
        return Result<RootRef<WidgetAssetExtension>>::Failure(named.Error());
    }

    const auto access = objects.OwnerAccess();
    auto created = objects.NewObject<WidgetAssetExtension>(access, type, Handle(), name.View());
    if (!created) {
        return created;
    }

    auto added = objects.AddReference(access, Handle(), extensions_, created.Value().Handle());
    if (!added) {
        (void)objects.RequestDestroy(access, created.Value().Handle());
        return Result<RootRef<WidgetAssetExtension>>::Failure(added.Error());
    }

    return created;
}

ObjectHandle WidgetAsset::FindExtension(ObjectRegistry& objects, TypeId type) const noexcept {
    const auto access = objects.OwnerAccess();
    for (const ObjectHandle extension : extensions_.View()) {
        auto lease = objects.AcquireType(access, extension);
        if (lease && lease.Value().Schema().id == type) {
            return extension;
        }
    }

    return {};
}

Span<const ObjectHandle> WidgetAsset::Extensions() const noexcept {
    return extensions_.View();
}

} // namespace rocks::ui
