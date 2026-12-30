#include <Core/Diagnostics/Log.h>

#include <UiWidget/Core/UserWidget.generated.h>
#include <UiWidget/Core/WidgetTree.generated.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogUserWidgetPlayer{"UiWidget"};

} // namespace

ObjectHandle UserWidget::OwningPlayer() const noexcept {
    return owningPlayer_;
}

Result<void> UserWidget::SetOwningPlayer(ObjectRegistry& objects,
                                         ObjectHandle localPlayer) noexcept {
    owningPlayer_ = localPlayer;
    if (Tree().IsNull()) {
        return Result<void>::Success();
    }

    // UE SetPlayerContext처럼 자기 트리의 하위 UserWidget을 덮어쓴다(UserWidget.cpp 1426–1442행).
    // 하위 호출이 다시 그 아래 트리를 돈다.
    const auto access = objects.OwnerAccess();
    auto tree = objects.Resolve<WidgetTree>(access, Tree());
    if (!tree) {
        return Result<void>::Failure(tree.Error());
    }

    auto widgets = tree.Value().Get().Value()->GetAllWidgets(objects);
    if (!widgets) {
        return Result<void>::Failure(widgets.Error());
    }

    for (const auto handle : widgets.Value()) {
        auto child = objects.ResolveForWrite<UserWidget>(access, handle);
        if (!child) {
            if (child.Error() == ErrorCode::TypeMismatch) {
                continue;
            }

            return Result<void>::Failure(child.Error());
        }

        auto set = child.Value().Get().Value()->SetOwningPlayer(objects, localPlayer);
        if (!set) {
            return set;
        }
    }

    return Result<void>::Success();
}

ObjectHandle UserWidget::NearestOwningPlayer(ObjectRegistry& objects,
                                             ObjectHandle widget) noexcept {
    const auto access = objects.OwnerAccess();
    auto current = widget;
    while (!current.IsNull()) {
        auto user = objects.Resolve<UserWidget>(access, current);
        if (user) {
            return user.Value().Get().Value()->owningPlayer_;
        }

        if (user.Error() != ErrorCode::TypeMismatch) {
            Log::Warning(LogUserWidgetPlayer,
                         "Could not read an ancestor widget for its owning player ({Error})",
                         user.Error());
            return {};
        }

        auto outer = objects.GetOuter(access, current);
        if (!outer) {
            Log::Warning(LogUserWidgetPlayer,
                         "Could not walk to an ancestor widget for its owning player ({Error})",
                         outer.Error());
            return {};
        }

        current = outer.Value();
    }

    return {};
}

void UserWidget::InheritOwningPlayer(ObjectRegistry& objects) noexcept {
    if (!owningPlayer_.IsNull()) {
        return;
    }

    // 자기 자신은 건너뛰고 outer(보통 부모 화면의 WidgetTree)부터 올라간다.
    auto outer = objects.GetOuter(objects.OwnerAccess(), Handle());
    if (!outer) {
        Log::Warning(LogUserWidgetPlayer,
                     "Could not find the outer of a user widget to inherit its owning player "
                     "({Error})",
                     outer.Error());
        return;
    }

    if (!outer.Value().IsNull()) {
        owningPlayer_ = NearestOwningPlayer(objects, outer.Value());
    }
}

} // namespace rocks::ui
