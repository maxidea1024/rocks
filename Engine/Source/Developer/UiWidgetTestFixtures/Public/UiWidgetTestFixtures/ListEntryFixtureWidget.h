#pragma once

#include <Meta/Annotations.h>
#include <Object/ObjectHandle.h>
#include <UiWidget/Core/UserWidget.h>
#include <UiWidget/Lists/IUserObjectListEntry.h>

namespace rocks::ui_widget_fixture {

// 목록 엔트리 계약의 시험 엔트리다(Docs/Design/UiToolkit/53-Ut6Completion/53.07-Uh3Design.ko.md
// 53.7.1절). 알림마다 trace 끝에 숫자를 붙인다: 항목 설정 1, 선택 2, 선택 해제 3, 반납 4, 펼침 5,
// 접힘 6(부른 순서를 십진 자리로 남긴다). 반납되면 항목·선택·펼침 기록을 비운다(목록은 반납한
// 행에 선택 해제를 알리지 않는다 — UE NativeOnEntryReleased). selectable이 거짓이면 행을 고를 수
// 없다.
ROCKS_CLASS()
class ListEntryFixtureWidget : public ui::UserWidget, public ui::IUserObjectListEntry {
    ROCKS_GENERATED_BODY()

public:
    explicit ListEntryFixtureWidget(Allocator& allocator) noexcept : ui::UserWidget(allocator) {
    }

    void OnListItemObjectSet(ObjectHandle value) noexcept override {
        item = value;
        ++itemSets;
        Mark(1);
    }

    void OnItemSelectionChanged(bool value) noexcept override {
        selected = value;
        ++selectionChanges;
        Mark(value ? 2 : 3);
    }

    void OnItemExpansionChanged(bool value) noexcept override {
        expanded = value;
        Mark(value ? 5 : 6);
    }

    void OnEntryReleased() noexcept override {
        item = {};
        selected = false;
        expanded = false;
        ++releases;
        Mark(4);
    }

    bool IsListItemSelectable() const noexcept override {
        return selectable;
    }

    // 시험이 읽고 바꾸는 기록이다(저장하지 않는다).
    ROCKS_NATIVE() ObjectHandle item;
    ROCKS_NATIVE() int64 trace = 0;
    ROCKS_NATIVE() int32 itemSets = 0;
    ROCKS_NATIVE() int32 selectionChanges = 0;
    ROCKS_NATIVE() int32 releases = 0;
    ROCKS_NATIVE() bool selected = false;
    ROCKS_NATIVE() bool expanded = false;
    ROCKS_NATIVE() bool selectable = true;

private:
    void Mark(int64 digit) noexcept {
        trace = trace * 10 + digit;
    }
};

} // namespace rocks::ui_widget_fixture
