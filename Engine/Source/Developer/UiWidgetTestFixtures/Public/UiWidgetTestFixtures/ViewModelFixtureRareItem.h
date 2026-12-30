#pragma once

#include <Meta/Annotations.h>
#include <UiWidgetTestFixtures/ViewModelFixtureItem.h>

namespace rocks::ui_widget_fixture {

// 파생 항목 ViewModel이다(53.7.4절 2항 — 원소 공변: 파생 원소 배열도 목록 items에 잇는다).
ROCKS_CLASS()
class ViewModelFixtureRareItem : public ViewModelFixtureItem {
    ROCKS_GENERATED_BODY()

public:
    explicit ViewModelFixtureRareItem(Allocator& allocator) noexcept
        : ViewModelFixtureItem(allocator) {
    }

    ROCKS_PROPERTY() int32 rarity = 0;
};

} // namespace rocks::ui_widget_fixture
