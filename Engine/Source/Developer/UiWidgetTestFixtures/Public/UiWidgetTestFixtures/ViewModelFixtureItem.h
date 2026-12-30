#pragma once

#include <Meta/Annotations.h>
#include <Object/Object.h>
#include <Object/ObjectRefArray.h>

namespace rocks::ui_widget_fixture {

// 목록 항목 ViewModel이다(Docs/Design/UiToolkit/53-Ut6Completion/53.07-Uh3Design.ko.md 53.7.4절 —
// 객체 배열 결합의 원소). owned는 엔트리 위젯(CheckBox checked)에 잇는 Notify 값, children은 트리
// childrenField가 읽는 자식 배열이다.
ROCKS_CLASS()
class ViewModelFixtureItem : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit ViewModelFixtureItem(Allocator& allocator) noexcept : children(allocator) {
    }

    ROCKS_PROPERTY(Notify) bool owned = false;
    ROCKS_PROPERTY() ObjectRefArray<ViewModelFixtureItem> children;
};

} // namespace rocks::ui_widget_fixture
