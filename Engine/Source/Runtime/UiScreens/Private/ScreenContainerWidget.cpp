#include <UiScreens/ScreenContainerWidget.h>

namespace rocks::ui {

ScreenContainerWidget::ScreenContainerWidget() noexcept {
    // 화면만 담는 틀이라 UE 패널처럼 자기 hit만 빠진다(Docs/Design/UiToolkit 46.2절).
    InitDefaultVisibility(WidgetVisibility::SelfHitTestInvisible);
}

Result<void> ScreenContainerWidget::BindPlayer(uint32 user) noexcept {
    if (auto view = CachedElement(); view && (!bound_ || user_ != user)) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    bound_ = true;
    user_ = user;
    return Result<void>::Success();
}

Result<SharedPtr<Element>> ScreenContainerWidget::BuildElement(ObjectRegistry& objects) noexcept {
    return bound_ ? CreateContainer(objects, user_)
                  : Result<SharedPtr<Element>>::Failure(ErrorCode::NotReady);
}

SharedPtr<ScreenContainer> ScreenContainerWidget::NativeContainer() const noexcept {
    auto live = CachedElement();
    return SharedPtr<ScreenContainer>(live, StaticElementCast<ScreenContainer>(live.Get()));
}

Result<ObjectHandle> ScreenContainerWidget::PushScreen(ClassRef<Screen> type) noexcept {
    auto live = NativeContainer();
    return live ? live->AddScreen(type) : Result<ObjectHandle>::Failure(ErrorCode::NotReady);
}

Result<void> ScreenContainerWidget::PushScreen(ObjectHandle screen) noexcept {
    auto live = NativeContainer();
    return live ? live->AddScreen(screen) : Result<void>::Failure(ErrorCode::NotReady);
}

Result<void> ScreenContainerWidget::RemoveScreen(ObjectHandle screen) noexcept {
    auto live = NativeContainer();
    return live ? live->RemoveScreen(screen) : Result<void>::Failure(ErrorCode::NotReady);
}

Result<void> ScreenContainerWidget::ClearScreens() noexcept {
    auto live = NativeContainer();
    return live ? live->ClearScreens() : Result<void>::Success();
}

usize ScreenContainerWidget::ScreenCount() const noexcept {
    auto live = NativeContainer();
    return live ? live->ScreenCount() : 0;
}

ObjectHandle ScreenContainerWidget::ActiveScreen() const noexcept {
    auto live = NativeContainer();
    return live ? live->ActiveScreen() : ObjectHandle{};
}

void ScreenContainerWidget::ReleaseElements() noexcept {
    // 화면 통지 안에서 불려 Busy이면 남은 화면은 컨테이너 소멸자가 미룬 해체로 넘긴다(21.4절).
    if (auto live = NativeContainer()) {
        (void)live->ReleaseScreens();
    }

    Widget::ReleaseElements();
}
} // namespace rocks::ui
