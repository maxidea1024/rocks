#include "ExtensionObjectName.h"
#include <UiWidget/Core/UserWidget.h>
#include <UiWidget/Core/UserWidget.generated.h>
#include <UiWidget/Extensions/UserWidgetExtension.generated.h>
#include <UiWidget/ViewModel/WidgetViewModels.h>
#include <UiWidget/ViewModel/WidgetViewModels.generated.h>

#include <Core/Diagnostics/Log.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogUserWidgetExtensions{"UiWidget.Extension"};

// 도구 이름이 없는 확장 타입의 기본 객체 이름이다.
constexpr StringView DefaultExtensionName = "Extension";

} // namespace

ObjectHandle UserWidget::FindExtension(ObjectRegistry& objects, TypeId type) const noexcept {
    const auto access = objects.OwnerAccess();
    for (const ObjectHandle extension : extensions_.View()) {
        auto lease = objects.AcquireType(access, extension);
        if (lease && lease.Value().IsA(type)) {
            return extension;
        }
    }

    return {};
}

Result<ObjectHandle> UserWidget::AddExtension(ObjectRegistry& objects, TypeId type) noexcept {
    auto lease = objects.Types().Acquire(type);
    if (!lease) {
        return Result<ObjectHandle>::Failure(lease.Error());
    }

    if (!lease.Value().IsA(GeneratedType<UserWidgetExtension>::Id())) {
        return Result<ObjectHandle>::Failure(ErrorCode::TypeMismatch);
    }

    const auto toolName = lease.Value().Schema().toolName;
    const StringView base =
        toolName.IsEmpty() ? DefaultExtensionName : StringView(toolName.Data(), toolName.Size());
    StringBuilder<> name(objects.ObjectAllocator());
    if (auto named = FindFreeChildName(objects, Handle(), base, name); !named) {
        return Result<ObjectHandle>::Failure(named.Error());
    }

    const auto access = objects.OwnerAccess();
    auto created = objects.NewObject<UserWidgetExtension>(access, type, Handle(), name.View());
    if (!created) {
        return Result<ObjectHandle>::Failure(created.Error());
    }

    const ObjectHandle extension = created.Value().Handle();
    if (auto added = objects.AddReference(access, Handle(), extensions_, extension); !added) {
        (void)objects.RequestDestroy(access, extension);
        return Result<ObjectHandle>::Failure(added.Error());
    }

    // 이미 지난 수명 사건을 따라 부른다(UE UUserWidget::AddExtension).
    auto borrowed = objects.ResolveForWrite<UserWidgetExtension>(access, extension);
    if (!borrowed) {
        return Result<ObjectHandle>::Failure(borrowed.Error());
    }

    UserWidgetExtension& added = *borrowed.Value().Get().Value();
    if (initialized_) {
        added.OnInitialize(objects, *this);
    }

    if (extensionsPreConstructed_) {
        added.OnPreConstruct(objects, *this);
    }

    if (extensionsConstructed_) {
        added.OnConstruct(objects, *this);
    }

    return Result<ObjectHandle>::Success(extension);
}

Result<void> UserWidget::RemoveExtension(ObjectRegistry& objects, ObjectHandle extension) noexcept {
    bool listed = false;
    for (const ObjectHandle candidate : extensions_.View()) {
        listed = listed || candidate == extension;
    }

    if (!listed) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const auto access = objects.OwnerAccess();
    if (auto removed = objects.RemoveReference(access, Handle(), extensions_, extension);
        !removed) {
        return removed;
    }

    if (!extensionsConstructed_) {
        return Result<void>::Success();
    }

    auto borrowed = objects.ResolveForWrite<UserWidgetExtension>(access, extension);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    borrowed.Value().Get().Value()->OnDestruct(objects, *this);
    return Result<void>::Success();
}

Span<const ObjectHandle> UserWidget::Extensions() const noexcept {
    return extensions_.View();
}

Result<void> UserWidget::SetViewModel(ObjectRegistry& objects, StringView name,
                                      ObjectHandle model) noexcept {
    const ObjectHandle extension = FindExtension(objects, GeneratedType<WidgetViewModels>::Id());
    if (extension.IsNull()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    auto models = objects.ResolveForWrite<WidgetViewModels>(objects.OwnerAccess(), extension);
    if (!models) {
        return Result<void>::Failure(models.Error());
    }

    return models.Value().Get().Value()->SetViewModel(objects, name, model);
}

Result<ObjectHandle> UserWidget::ViewModel(ObjectRegistry& objects,
                                           StringView name) const noexcept {
    const ObjectHandle extension = FindExtension(objects, GeneratedType<WidgetViewModels>::Id());
    if (extension.IsNull()) {
        return Result<ObjectHandle>::Failure(ErrorCode::NotFound);
    }

    auto models = objects.Resolve<WidgetViewModels>(objects.OwnerAccess(), extension);
    if (!models) {
        return Result<ObjectHandle>::Failure(models.Error());
    }

    return models.Value().Get().Value()->ViewModel(name);
}

void UserWidget::SetViewModelCollection(ObjectHandle collection) noexcept {
    viewModelCollection_ = collection;
}

ObjectHandle UserWidget::ViewModelCollectionHandle() const noexcept {
    return viewModelCollection_;
}

ObjectHandle UserWidget::NearestViewModelCollection(ObjectRegistry& objects,
                                                    ObjectHandle widget) noexcept {
    const auto access = objects.OwnerAccess();
    auto current = widget;
    while (!current.IsNull()) {
        auto user = objects.Resolve<UserWidget>(access, current);
        if (user) {
            const ObjectHandle collection = user.Value().Get().Value()->viewModelCollection_;
            if (!collection.IsNull()) {
                return collection;
            }
        } else if (user.Error() != ErrorCode::TypeMismatch) {
            Log::Warning(
                LogUserWidgetExtensions,
                "Could not read an ancestor widget for its view model collection ({Error})",
                ErrorCodeName(user.Error()));
            return {};
        }

        auto outer = objects.GetOuter(access, current);
        if (!outer) {
            Log::Warning(LogUserWidgetExtensions,
                         "Could not walk to an ancestor widget for its view model collection "
                         "({Error})",
                         ErrorCodeName(outer.Error()));
            return {};
        }

        current = outer.Value();
    }

    return {};
}

void UserWidget::RunExtensionHook(
    ObjectRegistry& objects,
    void (UserWidgetExtension::*hook)(ObjectRegistry&, UserWidget&) noexcept) noexcept {
    if (extensions_.View().IsEmpty()) {
        return;
    }

    // 확장이 다른 확장을 더하거나 뗄 수 있어 사본 순서로 돈다(UE LocalExtensions).
    Array<ObjectHandle> snapshot(objects.ObjectAllocator());
    if (auto copied = snapshot.TryAppend(extensions_.View()); !copied) {
        Log::Warning(LogUserWidgetExtensions,
                     "Could not copy the user widget extension list ({Error}); the lifecycle "
                     "hook is skipped",
                     ErrorCodeName(copied.Error()));
        return;
    }

    const auto access = objects.OwnerAccess();
    for (const ObjectHandle extension : snapshot) {
        auto borrowed = objects.ResolveForWrite<UserWidgetExtension>(access, extension);
        if (!borrowed) {
            Log::Warning(LogUserWidgetExtensions,
                         "Could not resolve a user widget extension ({Error}); its lifecycle "
                         "hook is skipped",
                         ErrorCodeName(borrowed.Error()));
            continue;
        }

        (borrowed.Value().Get().Value()->*hook)(objects, *this);
    }
}

} // namespace rocks::ui
