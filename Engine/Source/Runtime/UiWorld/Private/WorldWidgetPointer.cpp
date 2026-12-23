#include <UiWorld/WorldWidgetComponent.generated.h>
#include <UiWorld/WorldWidgetPointer.h>

namespace rocks::ui {

void WorldWidgetFocus::MoveTo(World& world, uint32 user, ObjectHandle component) noexcept {
    if (component_ == component) {
        return;
    }

    if (auto old =
            world.Objects().ResolveForWrite<WorldWidgetComponent>(world.Access(), component_)) {
        auto& widget = *old.Value().Get().Value();
        (void)widget.WindowApplication().SetFocus(user, SharedPtr<Element>{});
        widget.RequestRedraw();
    }

    component_ = component;
}

Result<bool> WorldWidgetFocus::RouteKey(World& world, uint32 user,
                                        const input::InputEvent& event) noexcept {
    if (component_.IsNull()) {
        return Result<bool>::Success(false);
    }

    auto component =
        world.Objects().ResolveForWrite<WorldWidgetComponent>(world.Access(), component_);
    if (!component) {
        component_ = {};
        return Result<bool>::Success(false);
    }

    auto& widget = *component.Value().Get().Value();
    widget.RequestRedraw();
    return widget.RouteVirtualKey(user, event);
}

void WorldWidgetPointer::SetRay(const Vec3d& origin, const Vec3d& direction) noexcept {
    origin_ = origin;
    direction_ = direction;
}

bool WorldWidgetPointer::SetHovered(World& world, uint32 user, ObjectHandle component) noexcept {
    if (hovered_ == component) {
        return false;
    }

    const ObjectHandle previous = hovered_;
    hovered_ = component;
    if (auto old =
            world.Objects().ResolveForWrite<WorldWidgetComponent>(world.Access(), previous)) {
        auto& widget = *old.Value().Get().Value();
        widget.WindowApplication().ClearHover(user);
        widget.WindowApplication().ForgetPointer(user);
        widget.RequestRedraw();
    }

    return true;
}

ObjectHandle WorldWidgetPointer::Target(World& world, uint32 user) noexcept {
    return HasCapture(world, user) ? captured_ : hovered_;
}

bool WorldWidgetPointer::HasCapture(World& world, uint32 user) noexcept {
    if (captured_.IsNull()) {
        return false;
    }

    auto component =
        world.Objects().ResolveForWrite<WorldWidgetComponent>(world.Access(), captured_);
    if (!component || !component.Value().Get().Value()->WindowApplication().HasPointerCapture(
                          source_, user, index_)) {
        captured_ = {};
    }

    return !captured_.IsNull();
}

Result<bool> WorldWidgetPointer::Route(World& world, uint32 user, PointerEvent event) noexcept {
    const ObjectHandle target = Target(world, user);
    if (target.IsNull()) {
        return Result<bool>::Success(false);
    }

    auto component = world.Objects().ResolveForWrite<WorldWidgetComponent>(world.Access(), target);
    if (!component) {
        return Result<bool>::Failure(component.Error());
    }

    event.source = source_;
    event.pointerId = index_;
    event.userId = user;
    auto& widget = *component.Value().Get().Value();
    widget.RequestRedraw();
    return widget.RoutePointerRay(origin_, direction_, event);
}

Result<bool> WorldWidgetPointer::Press(World& world, uint32 user, WorldWidgetFocus& focus,
                                       input::MouseButton button, uint8 clickCount) noexcept {
    const ObjectHandle target = Target(world, user);
    if (target.IsNull()) {
        return Result<bool>::Success(false);
    }

    PointerEvent event{PointerEventType::Down, {}};
    event.button = button;
    event.clickCount = clickCount;
    auto routed = Route(world, user, event);
    if (!routed) {
        return routed;
    }

    auto component = world.Objects().ResolveForWrite<WorldWidgetComponent>(world.Access(), target);
    if (!component) {
        // 처리기가 이 위젯을 지웠다.
        return routed;
    }

    auto& widget = *component.Value().Get().Value();
    auto& app = widget.WindowApplication();
    if (app.HasPointerCapture(source_, user, index_)) {
        captured_ = target;
    }

    if (!widget.IsWindowFocusable()) {
        (void)app.SetFocus(user, SharedPtr<Element>{});
    }

    focus.MoveTo(world, user, app.GetFocus(user) ? target : ObjectHandle{});
    return routed;
}

Result<bool> WorldWidgetPointer::Release(World& world, uint32 user,
                                         input::MouseButton button) noexcept {
    PointerEvent event{PointerEventType::Up, {}};
    event.button = button;
    return Route(world, user, event);
}

void WorldWidgetPointer::Reset(World& world, uint32 user) noexcept {
    if (HasCapture(world, user)) {
        (void)Route(world, user, {PointerEventType::Cancel, {}});
    }

    captured_ = {};
    (void)SetHovered(world, user, {});
}

} // namespace rocks::ui
