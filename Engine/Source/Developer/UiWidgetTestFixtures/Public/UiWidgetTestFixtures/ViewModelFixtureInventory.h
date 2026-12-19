#pragma once

#include <Meta/Annotations.h>
#include <Object/Object.h>
#include <Object/ObjectRefArray.h>
#include <Object/ObjectRefs.h>
#include <UiWidgetTestFixtures/ViewModelFixtureRareItem.h>

namespace rocks::ui_widget_fixture {

// 목록 화면 ViewModel이다(53.7.4절 — 객체 배열 결합의 소스). items는 Notify 항목 배열,
// quietItems는 통지가 없는 배열(RUI1015), rareItems는 파생 원소 배열, weight는 배열이 아닌 Notify
// 값(RUI1003), nested는 경로 결합(nested → items)의 Notify 참조다.
ROCKS_CLASS()
class ViewModelFixtureInventory : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit ViewModelFixtureInventory(Allocator& allocator) noexcept
        : items(allocator), quietItems(allocator), rareItems(allocator) {
    }

    ROCKS_PROPERTY(Notify) ObjectRefArray<ViewModelFixtureItem> items;
    ROCKS_PROPERTY() ObjectRefArray<ViewModelFixtureItem> quietItems;
    ROCKS_PROPERTY(Notify) ObjectRefArray<ViewModelFixtureRareItem> rareItems;
    ROCKS_PROPERTY(Notify) float weight = 0.0f;
    ROCKS_PROPERTY(Notify) ObjectRef<ViewModelFixtureInventory> nested;
};

} // namespace rocks::ui_widget_fixture
