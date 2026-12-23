#pragma once

#include <Core/Math/Color.h>
#include <Core/Math/Vector4.h>
#include <Meta/Annotations.h>
#include <Object/Object.h>

namespace rocks::ui_widget_fixture {

// 긴 소스 경로의 끝 객체다(Docs/Design/UiToolkit 53.5.3절 6항 — player.stats.health). health는
// Notify, quiet는 통지가 없는 값이다. tone·margin은 칸 넷짜리 struct 결합(53.7.5절 6항 c)의 소스다.
ROCKS_CLASS()
class ViewModelFixtureStats : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit ViewModelFixtureStats(Allocator&) noexcept {
    }

    ROCKS_PROPERTY(Notify) float health = 0.0f;
    ROCKS_PROPERTY() float quiet = 0.0f;
    ROCKS_PROPERTY(Notify) LinearColor tone { 1, 1, 1, 1 };
    ROCKS_PROPERTY(Notify) Vec4 margin {};
};

} // namespace rocks::ui_widget_fixture
