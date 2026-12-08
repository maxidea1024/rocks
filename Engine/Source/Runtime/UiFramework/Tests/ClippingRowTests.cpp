#include <TestSupport/Test.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/ClippingRow.h>

#include "BasicsBench.h"

// 넘침 줄 시험이다(Docs/Design/UiToolkit 32.3절 — UE SClippingHorizontalBox): 앞에서부터 넣고
// 넘치면 넘침 버튼 자리를 남겨 뒤쪽을 잘라 내며, 잘린 항목은 보이기를 건드리지 않고 활성 자식에서
// 빠진다.

namespace rocks::ui {

namespace {

// 여백 없는 고정 크기 버튼이다(초점을 받는다).
SharedPtr<Button> MakeBlock(Allocator& allocator, Vec2 size) noexcept {
    auto button = SharedPtr<Button>::TryMake(allocator, allocator);
    if (!button) {
        return {};
    }

    (void)button.Value()->SetStyle(ButtonStyle{});
    button.Value()->SetDesiredSize(size);
    return button.Value();
}

bool IsActive(const ClippingRow& row, const Element& child) noexcept {
    for (const auto& active : row.ActiveChildren()) {
        if (active.Get() == &child) {
            return true;
        }
    }

    return false;
}

// 뷰포트 100 폭에 30 폭 항목 넷(합 120)과 20 폭 넘침 버튼을 둔 줄이다.
struct RowFixture {
    BasicsBench bench;
    SharedPtr<ClippingRow> row;
    SharedPtr<Button> items[4];
    SharedPtr<Button> overflow;
    Array<usize> cleaned{bench.allocator};

    bool Make(float itemWidth = 30.0f) noexcept {
        auto made = SharedPtr<ClippingRow>::TryMake(bench.allocator, bench.allocator);
        if (!made) {
            return false;
        }

        row = made.Value();
        for (auto& item : items) {
            item = MakeBlock(bench.allocator, {itemWidth, 10});
            if (!item || !row->TryAddItem(item)) {
                return false;
            }
        }

        overflow = MakeBlock(bench.allocator, {20, 10});
        if (!overflow || !row->SetOverflowButton(overflow)) {
            return false;
        }

        row->SetOnClippedCleanup(Delegate<void(usize)>::CreateLambda(
            [this](usize index) noexcept { (void)cleaned.TryPushBack(index); }));
        return bench.Make(row);
    }
};

} // namespace

TEST(UiFramework_ClippingRowClipsTrailingItemsAndShowsOverflow) {
    RowFixture fixture;
    REQUIRE(fixture.Make());
    ClippingRow& row = *fixture.row;
    // 원하는 폭은 항목 합이다(넘침 버튼 제외).
    CHECK(row.GetDesiredSize().x == 120.0f);
    REQUIRE(fixture.bench.Frame());
    // 넘침 버튼 자리(20)를 남긴 80 안에 두 항목이 든다.
    CHECK(row.IsOverflowing());
    CHECK(!row.IsClipped(0) && !row.IsClipped(1) && row.IsClipped(2) && row.IsClipped(3));
    CHECK(IsActive(row, *fixture.items[1]) && !IsActive(row, *fixture.items[2]));
    CHECK(IsActive(row, *fixture.overflow));
    // 보이기는 건드리지 않는다.
    CHECK(fixture.items[3]->GetVisibility() == Visibility::Visible);
    CHECK(fixture.overflow->GetGeometry().render.Apply({}).x == 80.0f);
    CHECK(row.ItemCount() == 4 && row.OverflowButton() == fixture.overflow.Get());
}

TEST(UiFramework_ClippingRowShowsEverythingWhenWithinRoundedWidth) {
    RowFixture fixture;
    // 25 × 4 = 100 — 정확히 들어가면 자르지 않는다(넘침 버튼도 활성 밖).
    REQUIRE(fixture.Make(25.0f));
    REQUIRE(fixture.bench.Frame());
    ClippingRow& row = *fixture.row;
    CHECK(!row.IsOverflowing());
    CHECK(!row.IsClipped(3));
    CHECK(!IsActive(row, *fixture.overflow));
    CHECK(row.ActiveChildren().Size() == 4);
}

TEST(UiFramework_ClippingRowRestoresItemsAndCleansUpFocusNextFrame) {
    RowFixture fixture;
    REQUIRE(fixture.Make());
    ClippingRow& row = *fixture.row;
    REQUIRE(row.IsOverflowing());
    // 처음 잘릴 때 다음 프레임에 잘린 항목마다 정리 콜백이 온다.
    REQUIRE(fixture.bench.Frame());
    REQUIRE(fixture.cleaned.Size() == 2);
    CHECK(fixture.cleaned[0] == 2 && fixture.cleaned[1] == 3);

    // 항목 하나를 접으면(보이기 묶음 흉내) 나머지 셋(90)이 모두 들어가 잘림이 없어진다.
    fixture.items[0]->SetVisibility(Visibility::Collapsed);
    REQUIRE(fixture.bench.Frame());
    CHECK(!row.IsOverflowing() && !row.IsClipped(2) && !row.IsClipped(3));

    // 잘린 항목이 초점을 들고 있으면 다음 프레임에 넘침 버튼으로 옮긴다.
    fixture.items[0]->SetVisibility(Visibility::Visible);
    REQUIRE(fixture.bench.app.SetFocus(0, fixture.items[2]));
    REQUIRE(fixture.bench.Frame());
    REQUIRE(row.IsClipped(2));
    REQUIRE(fixture.bench.Frame());
    CHECK(fixture.bench.app.GetFocus(0).Get() == fixture.overflow.Get());

    // 항목을 빼면 다시 다 들어가고, 넘침 버튼이 사라졌다고 IndexNone으로 알린다.
    fixture.cleaned.Clear();
    REQUIRE(row.RemoveChild(*fixture.items[3]));
    REQUIRE(row.RemoveChild(*fixture.items[2]));
    REQUIRE(fixture.bench.Frame());
    CHECK(!row.IsOverflowing());
    REQUIRE(fixture.bench.Frame());
    REQUIRE(!fixture.cleaned.IsEmpty());
    CHECK(fixture.cleaned[0] == IndexNone);
    CHECK(row.ItemCount() == 2);
}

// 같은 자리 바꿈이다(Docs/Design/UiToolkit 42.7절 UWS3c3b — 툴바가 테마를 따를 때): 새 항목이 그
// 자리에 들고 옛 항목은 떨어지며, 항목 수·잘림 경계·넘침 버튼은 그대로다. 범위 밖·null·이미 붙은
// 항목은 InvalidArgument이고 아무것도 바꾸지 않는다.
TEST(UiFramework_ClippingRowReplacesItemInPlace) {
    RowFixture fixture;
    REQUIRE(fixture.Make());
    REQUIRE(fixture.bench.Frame());
    ClippingRow& row = *fixture.row;
    REQUIRE(!row.IsClipped(1) && row.IsClipped(2));
    auto replacement = MakeBlock(fixture.bench.allocator, {30, 10});
    auto spare = MakeBlock(fixture.bench.allocator, {30, 10});
    REQUIRE(replacement && spare);
    REQUIRE(row.ReplaceItem(1, replacement));
    CHECK(row.ItemCount() == 4 && row.ItemAt(1) == replacement.Get());
    CHECK(fixture.items[1]->Parent() == nullptr);
    CHECK(row.ItemAt(0) == fixture.items[0].Get() && row.ItemAt(2) == fixture.items[2].Get());
    CHECK(row.OverflowButton() == fixture.overflow.Get());
    CHECK(IsActive(row, *replacement) && !row.IsClipped(1) && row.IsClipped(2));
    REQUIRE(fixture.bench.Frame());
    CHECK(IsActive(row, *replacement) && row.IsClipped(2));

    auto outside = row.ReplaceItem(4, spare);
    CHECK(!outside && outside.Error() == ErrorCode::InvalidArgument);
    auto empty = row.ReplaceItem(0, {});
    CHECK(!empty && empty.Error() == ErrorCode::InvalidArgument);
    auto attached = row.ReplaceItem(0, fixture.items[2]);
    CHECK(!attached && attached.Error() == ErrorCode::InvalidArgument);
    CHECK(row.ItemAt(0) == fixture.items[0].Get() && row.ItemAt(2) == fixture.items[2].Get());
    CHECK(row.ItemCount() == 4 && spare->Parent() == nullptr);
}

// 잘린 칸을 바꾸면 새 항목은 활성 자식에 들지 않고 잘린 채로 재어진다. 넘침 버튼을 바꾸면 새
// 버튼이 마지막 자식이고 옛 버튼은 떨어진다(42.7절 UWS3c3b 리뷰 반영).
TEST(UiFramework_ClippingRowReplacesClippedItemAndOverflowButton) {
    RowFixture fixture;
    REQUIRE(fixture.Make());
    REQUIRE(fixture.bench.Frame());
    ClippingRow& row = *fixture.row;
    REQUIRE(row.IsClipped(3));
    auto clipped = MakeBlock(fixture.bench.allocator, {30, 10});
    auto overflow = MakeBlock(fixture.bench.allocator, {20, 10});
    REQUIRE(clipped && overflow);
    REQUIRE(row.ReplaceItem(3, clipped));
    REQUIRE(fixture.bench.Frame());
    CHECK(row.ItemAt(3) == clipped.Get() && row.IsClipped(3));
    CHECK(!IsActive(row, *clipped));
    CHECK(clipped->GetDesiredSize().x == 30.0f);

    REQUIRE(row.SetOverflowButton(overflow, {}));
    CHECK(row.OverflowButton() == overflow.Get());
    CHECK(row.ChildAt(row.ChildCount() - 1) == overflow.Get());
    CHECK(fixture.overflow->Parent() == nullptr && row.ItemCount() == 4);
    REQUIRE(fixture.bench.Frame());
    CHECK(IsActive(row, *overflow) && row.IsClipped(3));
}

// 넘침 버튼 넣기가 실패하면(이미 다른 곳에 붙은 버튼) 옛 버튼·초점 대상·여백이 그대로다(42.7절
// UWS4a 리뷰 반영).
TEST(UiFramework_ClippingRowKeepsOverflowButtonWhenInsertFails) {
    RowFixture fixture;
    REQUIRE(fixture.Make());
    REQUIRE(fixture.bench.Frame());
    ClippingRow& row = *fixture.row;
    REQUIRE(row.IsOverflowing());
    const Vec2 before = fixture.overflow->GetGeometry().render.Apply({});
    auto failed = row.SetOverflowButton(fixture.items[0], {5, 0, 5, 0});
    CHECK(!failed && failed.Error() == ErrorCode::InvalidArgument);
    CHECK(row.OverflowButton() == fixture.overflow.Get());
    CHECK(fixture.overflow->Parent() == &row && row.ItemCount() == 4);
    REQUIRE(fixture.bench.Frame());
    CHECK(fixture.overflow->GetGeometry().render.Apply({}) == before);
}

// 같은 앱에 다시 붙으면(호스트 알림) 버린 정리 예약을 다음 배치가 다시 건다(Docs/Design/UiToolkit
// 42.7절 UWS4b2 — 바뀜 판정은 처음 잘릴 때 한 번뿐이라 예약을 잃으면 정리 콜백이 오지 않았다).
TEST(UiFramework_ClippingRowKeepsCleanupAcrossReattach) {
    RowFixture fixture;
    REQUIRE(fixture.Make());
    ClippingRow& row = *fixture.row;
    REQUIRE(row.IsOverflowing());
    // 첫 배치가 건 정리 예약이 돌기 전에 떼었다가 같은 앱에 다시 붙인다.
    REQUIRE(fixture.bench.host->RemoveChild(row));
    REQUIRE(fixture.bench.host->TryAddChild(fixture.row));
    REQUIRE(fixture.bench.Frame());
    REQUIRE(fixture.bench.Frame());
    REQUIRE(fixture.cleaned.Size() == 2);
    CHECK(fixture.cleaned[0] == 2 && fixture.cleaned[1] == 3);
}

} // namespace rocks::ui
