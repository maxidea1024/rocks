#pragma once

#include <Meta/Annotations.h>
#include <Object/Object.h>

namespace rocks::ui_widget_fixture {

// 긴 소스 경로의 끝 객체다(Docs/Design/UiToolkit 53.5.3절 6항 — player.stats.health). health는
// Notify, quiet는 통지가 없는 값이다.
ROCKS_CLASS()
class ViewModelFixtureStats : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit ViewModelFixtureStats(Allocator&) noexcept {
    }

    ROCKS_PROPERTY(Notify) float health = 0.0f;
    ROCKS_PROPERTY() float quiet = 0.0f;
};

} // namespace rocks::ui_widget_fixture
