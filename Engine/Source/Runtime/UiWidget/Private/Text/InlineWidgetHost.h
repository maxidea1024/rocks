#pragma once

#include <Core/Containers/Array.h>
#include <Object/ObjectRegistry.h>
#include <UiCore/UiHostServices.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiWidget/Core/Widget.h>

namespace rocks::ui {

// 앱에 붙기 전에 버려진 인라인 Widget이다. Element도 함께 쥐어 해체 때 안쪽 UserWidget의
// OnDestruct가 자식을 볼 수 있게 한다(21.4절). 데코레이터가 갖고, 소멸자 밖에서 ReleaseAll로
// 해체한다.
struct InlineWidgetRemains {
    struct Item {
        RootRef<Widget> widget;
        SharedPtr<Element> content;
    };

    explicit InlineWidgetRemains(Allocator& allocator) noexcept : items(allocator) {
    }

    // 모인 Widget을 모두 해체한다. 해체 hook이 다시 들어와도 한 번씩만 한다.
    void ReleaseAll(ObjectRegistry& objects) noexcept;

    Array<Item> items;
};

// 글자 사이 Widget 하나를 감싸는 Element다(UE SObjectWidget — Docs/Design/UiToolkit/
// 53-Ut6Completion/53.09-Uh4Design.ko.md 53.9.3절 4항). Widget을 RootRef로 붙잡고, Widget은
// Element를 약하게만 가리키므로 순환이 없다.
class InlineWidgetHost final : public Overlay {
    ROCKS_UI_ELEMENT(InlineWidgetHost, Overlay)

public:
    // services는 글자 위젯이 붙은 앱의 호스트 묶음이다(붙기 전에 버려질 때의 해체 자리 — 없으면 빈
    // 포인터). 앱이 한 번도 없었으면 remains에 넘긴다.
    InlineWidgetHost(Allocator& allocator, ObjectRegistry& objects, RootRef<Widget> widget,
                     WeakPtr<UiHostServices> services,
                     WeakPtr<InlineWidgetRemains> remains) noexcept;
    // 사용자 hook을 소멸자에서 부르지 않는다. 해체는 앱의 대기열로 미룬다(21.4절).
    ~InlineWidgetHost() noexcept override;

    void OnUiHostServicesChanged() noexcept override;
    // 지금 해체한다(글자 위젯의 명시 해제). 두 번째부터는 아무 일도 하지 않는다.
    void Release() noexcept;

    static void ReleaseWidget(ObjectRegistry& objects, ObjectHandle widget) noexcept;

private:
    ObjectRegistry& objects_;
    RootRef<Widget> widget_;
    // 마지막으로 붙은 앱의 호스트 묶음이다(떨어질 때 지우지 않는다).
    WeakPtr<UiHostServices> services_;
    WeakPtr<InlineWidgetRemains> remains_;
};

} // namespace rocks::ui
