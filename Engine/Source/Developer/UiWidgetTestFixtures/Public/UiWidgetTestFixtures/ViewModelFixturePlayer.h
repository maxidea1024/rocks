#pragma once

#include <Meta/Annotations.h>
#include <Object/Object.h>
#include <Object/ObjectRefs.h>
#include <UiWidgetTestFixtures/ViewModelFixtureStats.h>

namespace rocks::ui_widget_fixture {

// 긴 소스 경로의 중간 객체다(Docs/Design/UiToolkit 53.5.3절 6항). stats는 Notify 객체 참조,
// quietStats는 통지가 없는 객체 참조, score는 Notify 값이다.
ROCKS_CLASS()
class ViewModelFixturePlayer : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit ViewModelFixturePlayer(Allocator&) noexcept {
    }

    ROCKS_PROPERTY(Notify) ObjectRef<ViewModelFixtureStats> stats;
    ROCKS_PROPERTY() ObjectRef<ViewModelFixtureStats> quietStats;
    ROCKS_PROPERTY(Notify) float score = 0.0f;
};

} // namespace rocks::ui_widget_fixture
