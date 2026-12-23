#pragma once

#include <Object/ObjectRegistry.h>
#include <UiCore/UiHostServices.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiWidget/Core/Widget.h>

namespace rocks::ui {

// 글자 사이 Widget 하나를 감싸는 Element다(UE SObjectWidget — Docs/Design/UiToolkit/
// 53-Ut6Completion/53.09-Uh4Design.ko.md 53.9.3절 4항). Widget을 RootRef로 붙잡고, Widget은
// Element를 약하게만 가리키므로 순환이 없다.
class InlineWidgetHost final : public Overlay {
    ROCKS_UI_ELEMENT(InlineWidgetHost, Overlay)

public:
    // services는 글자 위젯이 붙은 앱의 호스트 묶음이다(붙기 전에 버려질 때의 해체 자리 — 없으면 빈
    // 포인터).
    InlineWidgetHost(Allocator& allocator, ObjectRegistry& objects, RootRef<Widget> widget,
                     WeakPtr<UiHostServices> services) noexcept;
    // 사용자 hook을 소멸자에서 부르지 않는다. 해체는 앱의 대기열로 미룬다(21.4절).
    ~InlineWidgetHost() noexcept override;

    void OnUiHostServicesChanged() noexcept override;
    // 지금 해체한다(글자 위젯의 명시 해제). 두 번째부터는 아무 일도 하지 않는다.
    void Release() noexcept;

private:
    static void ReleaseWidget(ObjectRegistry& objects, ObjectHandle widget) noexcept;

    ObjectRegistry& objects_;
    RootRef<Widget> widget_;
    // 마지막으로 붙은 앱의 호스트 묶음이다(떨어질 때 지우지 않는다).
    WeakPtr<UiHostServices> services_;
};

} // namespace rocks::ui
