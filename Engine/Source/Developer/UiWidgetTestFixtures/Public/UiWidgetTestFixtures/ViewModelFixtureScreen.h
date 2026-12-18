#pragma once

#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>
#include <UiWidget/Core/UserWidget.h>
#include <UiWidgetTestFixtures/ViewModelFixturePlayer.h>

namespace rocks::ui_widget_fixture {

// PropertyPath 정의 경로의 컨트롤러다(Docs/Design/UiToolkit 53.5.3절 6항 — 경로 player → stats).
// player는 Notify 객체 참조다. Half는 변환 멤버 함수(Const·Pure — 7항), Bump는 Const가 아니라
// 거절 사례다.
ROCKS_CLASS()
class ViewModelFixtureScreen : public ui::UserWidget {
    ROCKS_GENERATED_BODY()

public:
    explicit ViewModelFixtureScreen(Allocator& allocator) noexcept : ui::UserWidget(allocator) {
    }

    ROCKS_FUNCTION(Pure) float Half(float value) const noexcept {
        return value / 2;
    }

    ROCKS_FUNCTION(Pure) float Bump(float value) noexcept {
        return value + 1;
    }

    ROCKS_PROPERTY(Notify) ObjectRef<ViewModelFixturePlayer> player;
};

} // namespace rocks::ui_widget_fixture
