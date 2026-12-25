#include <ToolElements/Drawers/DrawerFocus.h>

#include <Core/Diagnostics/Log.h>
#include <ToolElements/ToolElementsLog.h>
#include <UiFramework/Application/Application.h>

namespace rocks::ui {

namespace {

// 서랍이 초점을 주고 돌리는 키보드 사용자다.
constexpr uint32 DrawerUser = 0;

} // namespace

void DrawerFocus::Take(const Element& owner, const SharedPtr<Element>& target,
                       StringView drawer) noexcept {
    Application* app = Application::Find(owner);
    if (app == nullptr) {
        // 트리 밖(시험) — 초점 줄 곳이 없다.
        return;
    }

    const SharedPtr<Element> focus = app->GetFocus(DrawerUser);
    if (focus && target && focus->IsWithin(*target)) {
        // 이미 서랍 안이다. 돌아갈 요소는 처음 연 때의 것이다.
        return;
    }

    previous_ = WeakPtr<Element>(focus);
    if (auto focused = app->SetFocus(DrawerUser, target, FocusCause::Direct); !focused) {
        Log::Warning(LogToolElements, "Drawer '{Drawer}' could not take keyboard focus ({Error})",
                     drawer, ErrorCodeName(focused.Error()));
    }
}

void DrawerFocus::Inherit(const Element& body, const DrawerFocus& closing) noexcept {
    const SharedPtr<Element> previous = previous_.Lock();
    if (previous && previous->IsWithin(body)) {
        previous_ = closing.previous_;
    }
}

void DrawerFocus::Restore(const Element& owner, const Element& body, StringView drawer) noexcept {
    const SharedPtr<Element> previous = previous_.Lock();
    previous_.Reset();
    Application* app = Application::Find(owner);
    const SharedPtr<Element> focus =
        app != nullptr ? app->GetFocus(DrawerUser) : SharedPtr<Element>();
    if (!focus || !focus->IsWithin(body)) {
        // 바깥을 눌러 닫았거나 다른 요소가 이미 초점을 받았다.
        return;
    }

    if (previous && Application::Find(*previous) == app &&
        app->SetFocus(DrawerUser, previous, FocusCause::Direct)) {
        return;
    }

    if (auto cleared = app->SetFocus(DrawerUser, SharedPtr<Element>()); !cleared) {
        Log::Warning(LogToolElements, "Drawer '{Drawer}' could not give up focus ({Error})", drawer,
                     ErrorCodeName(cleared.Error()));
    }
}

} // namespace rocks::ui
