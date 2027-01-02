#include <Localization/Loc.h>
#include <TestSupport/Test.h>
#include <ToolElements/Controls/CheckBoxList.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Lists/HeaderRow.h>
#include <UiFramework/Lists/ListView.h>
#include <UiFramework/Tests/BasicsBench.h>

// 체크 목록 시험이다(Docs/Design/UiToolkit 41.3절 a3b — UE SCheckBoxList).

namespace rocks::ui {

namespace {

// 목록이 행을 만들 만한 크기다.
constexpr Vec2 CheckBoxListTestSize{90, 90};

// element 아래 체크 상자를 트리 순서로 모은다.
void CollectCheckBoxes(Element& element, Array<CheckBox*>& out) noexcept {
    if (auto* check = ElementCast<CheckBox>(&element)) {
        (void)out.TryPushBack(check);
    }

    for (usize i = 0; i < element.ChildCount(); ++i) {
        if (Element* child = element.ChildAt(i)) {
            CollectCheckBoxes(*child, out);
        }
    }
}

struct CheckBoxListFixture {
    BasicsBench bench;
    SharedPtr<CheckBoxList> list;
    int32 changes = 0;
    int32 lastIndex = 99;

    bool Make(bool headerCheck = true) noexcept {
        bench.shaper = MakeShaper(bench.allocator);
        if (!bench.shaper) {
            return false;
        }

        auto made =
            SharedPtr<CheckBoxList>::TryMake(bench.allocator, bench.allocator, bench.shaper);
        auto box = SharedPtr<SizeBox>::TryMake(bench.allocator, bench.allocator);
        if (!made || !box || !box.Value()->SetWidthOverride(CheckBoxListTestSize.x) ||
            !box.Value()->SetHeightOverride(CheckBoxListTestSize.y)) {
            return false;
        }

        list = made.Value();
        auto ready = list->Initialize(
            {.itemHeaderLabel = Loc("Test.Items", "Items"),
             .includeGlobalCheckBoxInHeaderRow = headerCheck,
             .onItemCheckStateChanged =
                 CheckBoxList::ItemChangedCallback::CreateLambda([this](int32 index) noexcept {
                     ++changes;
                     lastIndex = index;
                 })});
        return ready && box.Value()->TryAddChild(list) && bench.Make(box.Value());
    }

    bool Click(const Element& element) noexcept {
        const Vec2 at = BasicsBench::Center(element);
        return bench.Pointer(PointerEventType::Down, at) && bench.Pointer(PointerEventType::Up, at);
    }
};

} // namespace

// 머리 상태: 빈 목록 Unchecked, 모두 켜짐 Checked, 섞임 Indeterminate. 추가·빼기·값이 맞다.
TEST(ToolElements_CheckBoxListHeaderStateFollowsItems) {
    CheckBoxListFixture fixture;
    REQUIRE(fixture.Make());
    CheckBoxList& list = *fixture.list;
    CHECK(list.Count() == 0 && list.HeaderState() == CheckState::Unchecked);
    CHECK(list.AddItem(Loc("Test.A", "A"), true).Value() == 0);
    CHECK(list.HeaderState() == CheckState::Checked);
    CHECK(list.AddItem(Loc("Test.B", "B"), false).Value() == 1);
    CHECK(list.HeaderState() == CheckState::Indeterminate);
    CHECK(list.AddItem(Loc("Test.C", "C"), true).Value() == 2);
    CHECK(list.IsItemChecked(0) && !list.IsItemChecked(1) && list.IsItemChecked(2));
    CHECK(!list.IsItemChecked(3));

    Array<bool> values(fixture.bench.allocator);
    REQUIRE(list.Values(values));
    REQUIRE(values.Size() == 3);
    CHECK(values[0] && !values[1] && values[2]);

    REQUIRE(list.RemoveItem(1));
    CHECK(list.Count() == 2 && list.HeaderState() == CheckState::Checked);
    CHECK(list.RemoveItem(2).Error() == ErrorCode::InvalidArgument);
    REQUIRE(list.SetItemChecked(0, false));
    CHECK(list.HeaderState() == CheckState::Indeterminate);
    CHECK(list.SetItemChecked(5, true).Error() == ErrorCode::InvalidArgument);
    REQUIRE(list.SetItemChecked(1, false));
    CHECK(list.HeaderState() == CheckState::Unchecked);
    CHECK(fixture.changes == 0);
    list.RemoveAll();
    CHECK(list.Count() == 0 && list.HeaderState() == CheckState::Unchecked);
}

// 머리를 누르면 Unchecked면 모두 켜고, 섞였거나 Checked면 모두 끈다(콜백 -1 — UE SCheckBox).
TEST(ToolElements_CheckBoxListHeaderToggleSetsAll) {
    CheckBoxListFixture fixture;
    REQUIRE(fixture.Make());
    CheckBoxList& list = *fixture.list;
    REQUIRE(list.AddItem(Loc("Test.A", "A"), true));
    REQUIRE(list.AddItem(Loc("Test.B", "B"), false));
    REQUIRE(fixture.bench.Frame());
    CheckBox* header = list.HeaderCheckBox();
    REQUIRE(header);
    CHECK(header->GetState() == CheckState::Indeterminate);

    REQUIRE(fixture.Click(*header));
    CHECK(fixture.changes == 1 && fixture.lastIndex == -1);
    CHECK(!list.IsItemChecked(0) && !list.IsItemChecked(1));
    REQUIRE(fixture.bench.Frame());
    CHECK(header->GetState() == CheckState::Unchecked);

    REQUIRE(fixture.Click(*header));
    CHECK(fixture.changes == 2 && fixture.lastIndex == -1);
    CHECK(list.IsItemChecked(0) && list.IsItemChecked(1));
    CHECK(list.HeaderState() == CheckState::Checked);
}

// 행 체크 상자를 누르면 그 항목만 바뀌고 콜백은 항목 번호다. 머리 체크 상자를 빼면 숨는다.
TEST(ToolElements_CheckBoxListRowToggleReportsIndex) {
    CheckBoxListFixture fixture;
    REQUIRE(fixture.Make(false));
    CheckBoxList& list = *fixture.list;
    CHECK(list.HeaderCheckBox()->GetVisibility() == Visibility::Hidden);
    REQUIRE(list.AddItem(Loc("Test.A", "A"), false));
    REQUIRE(list.AddItem(Loc("Test.B", "B"), false));
    REQUIRE(fixture.bench.Frame());
    REQUIRE(fixture.bench.Frame());

    // 행 체크 상자는 목록 아래에 항목마다 하나다.
    Array<CheckBox*> rows(fixture.bench.allocator);
    CollectCheckBoxes(*list.List(), rows);
    REQUIRE(rows.Size() == 2);
    CheckBox* second = rows[1];
    REQUIRE(second);
    REQUIRE(fixture.Click(*second));
    CHECK(fixture.changes == 1);
    CHECK(fixture.lastIndex == 1);
    CHECK(!list.IsItemChecked(0) && list.IsItemChecked(1));
    CHECK(list.HeaderState() == CheckState::Indeterminate);
    REQUIRE(fixture.bench.Frame());
    CHECK(second->GetState() == CheckState::Checked);
}

// Initialize 전 추가는 NotReady, 빈 요소는 InvalidArgument, 두 번 Initialize는 AlreadyExists다.
// 머리 칸의 항목 열 글자는 itemHeaderLabel이다.
TEST(ToolElements_CheckBoxListFailures) {
    BasicsBench bench;
    bench.shaper = MakeShaper(bench.allocator);
    auto list = SharedPtr<CheckBoxList>::TryMake(bench.allocator, bench.allocator, bench.shaper);
    REQUIRE(bench.shaper && list);
    CHECK(list.Value()->AddItem(Loc("Test.A", "A"), true).Error() == ErrorCode::NotReady);
    REQUIRE(list.Value()->Initialize({}));
    CHECK(list.Value()->Initialize({}).Error() == ErrorCode::AlreadyExists);
    CHECK(list.Value()->AddItem(SharedPtr<Element>{}, true).Error() == ErrorCode::InvalidArgument);
    // 다른 트리에 있는 요소는 떼어 오지 않는다.
    auto parent = SharedPtr<SizeBox>::TryMake(bench.allocator, bench.allocator);
    auto child = SharedPtr<SizeBox>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(parent && child && parent.Value()->TryAddChild(child.Value()));
    CHECK(list.Value()->AddItem(SharedPtr<Element>(child.Value()), true).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(child.Value()->Parent() == parent.Value().Get() && list.Value()->Count() == 0);
    REQUIRE(list.Value()->Header());
    CHECK(list.Value()->Header()->ColumnCount() == 2);
    CHECK(list.Value()->Header()->ColumnId(0) == "CheckBox");
    CHECK(list.Value()->Header()->ColumnId(1) == "Item");
    // 머리 칸 내용(HeaderColumnArgs::content): 체크 열 머리 칸이 모두 체크 상자를 담는다.
    Array<CheckBox*> inHeader(bench.allocator);
    CollectCheckBoxes(*list.Value()->Header(), inHeader);
    REQUIRE(inHeader.Size() == 1);
    CHECK(inHeader[0] == list.Value()->HeaderCheckBox());
}

} // namespace rocks::ui
