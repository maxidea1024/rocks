#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiFramework/Layout/FitBox.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Layout/WrapStack.h>

// UP1c UE 기준값으로 맞춘 WrapStack·FitBox 동작이다(Docs/Design/UiToolkit/47-UeParityDump.ko.md
// 47.3.1·47.3.2절). 장면 기준값과 같은 수를 Element API로 직접 본다.

namespace rocks::ui {

namespace wrap_fit_ue_parity_tests_file {

// 실패하면 빈 포인터다(시험이 REQUIRE로 본다).
SharedPtr<SizeBox> MakeFixedBox(Allocator& allocator, float width, float height) {
    auto box = SharedPtr<SizeBox>::TryMake(allocator, allocator);
    if (!box || !box.Value()->SetWidthOverride(width) || !box.Value()->SetHeightOverride(height)) {
        return {};
    }

    return box.Value();
}

Vec2 Origin(const Element& element) {
    return element.GetGeometry().layout.Apply({0, 0});
}

} // namespace wrap_fit_ue_parity_tests_file

// 끝 줄 정렬은 줄 시작을 floor(할당 폭 - 줄 폭)으로 옮긴다. 줄 폭은 간격을 포함한다(UE SWrapBox
// HAlign_Right — 기준값 WrapLineEnd).
TEST(UiFramework_WrapLineEndShiftsByFlooredRemainder) {
    SystemAllocator allocator;
    auto first = wrap_fit_ue_parity_tests_file::MakeFixedBox(allocator, 30.5f, 10);
    auto second = wrap_fit_ue_parity_tests_file::MakeFixedBox(allocator, 30, 10);
    auto third = wrap_fit_ue_parity_tests_file::MakeFixedBox(allocator, 50, 10);
    REQUIRE(first && second && third);

    WrapStack wrap(allocator);
    REQUIRE(wrap.SetPreferredExtent(100));
    REQUIRE(wrap.SetSpacing({3, 0}));
    wrap.SetLineAlignment(StackAlignment::End);
    REQUIRE(wrap.TryAddChild(first));
    REQUIRE(wrap.TryAddChild(second));
    REQUIRE(wrap.TryAddChild(third));
    REQUIRE(wrap.Prepass(1));
    REQUIRE(wrap.Arrange(Geometry::Root({200, 40}, {})));
    // 첫 줄 폭 = 30.5 + 3 + 30 = 63.5, floor(200 - 63.5) = 136.
    CHECK(wrap_fit_ue_parity_tests_file::Origin(*first) == Vec2(136, 0));
    CHECK(wrap_fit_ue_parity_tests_file::Origin(*second) == Vec2(169.5f, 0));
    CHECK(wrap_fit_ue_parity_tests_file::Origin(*third) == Vec2(150, 10));
}

// shrinksToLine 항목은 줄보다 길면 줄 길이로 줄고 혼자 한 줄을 쓴다. 켜지 않은 항목은 UE처럼
// 넘친다.
TEST(UiFramework_WrapSlotShrinksToLine) {
    SystemAllocator allocator;
    auto first = wrap_fit_ue_parity_tests_file::MakeFixedBox(allocator, 40, 10);
    auto wide = wrap_fit_ue_parity_tests_file::MakeFixedBox(allocator, 150, 10);
    auto last = wrap_fit_ue_parity_tests_file::MakeFixedBox(allocator, 40, 10);
    REQUIRE(first && wide && last);
    WrapStack wrap(allocator);
    REQUIRE(wrap.SetPreferredExtent(100));
    REQUIRE(wrap.SetSpacing({5, 2}));
    REQUIRE(wrap.TryAddSlot(first, {.shrinksToLine = true}));
    REQUIRE(wrap.TryAddSlot(wide, {.shrinksToLine = true}));
    REQUIRE(wrap.TryAddSlot(last, {.shrinksToLine = true}));
    REQUIRE(wrap.Prepass(1));
    CHECK(wrap.GetDesiredSize() == Vec2(100, 34));
    REQUIRE(wrap.Arrange(Geometry::Root({100, 40}, {})));
    CHECK(first->GetGeometry().size.x == 40);
    CHECK(wide->GetGeometry().size.x == 100);
    CHECK(wrap_fit_ue_parity_tests_file::Origin(*wide) == Vec2(0, 12));
    CHECK(wrap_fit_ue_parity_tests_file::Origin(*last) == Vec2(0, 24));

    REQUIRE(wrap.SetSlot(*wide, {}));
    REQUIRE(wrap.Prepass(1));
    CHECK(wrap.GetDesiredSize() == Vec2(150, 34));
    REQUIRE(wrap.Arrange(Geometry::Root({100, 40}, {})));
    CHECK(wide->GetGeometry().size.x == 150);
}

// 채움 줄 정렬은 slot 폭을 (할당 폭 - 간격 합) / (줄 폭 - 간격 합) 비율로 늘리고 뒤 slot을 민다
// (UE SWrapBox HAlign_Fill — 기준값 WrapLineFill).
TEST(UiFramework_WrapLineFillStretchesSlots) {
    SystemAllocator allocator;
    auto first = wrap_fit_ue_parity_tests_file::MakeFixedBox(allocator, 30, 10);
    auto second = wrap_fit_ue_parity_tests_file::MakeFixedBox(allocator, 30, 10);
    REQUIRE(first && second);

    WrapStack wrap(allocator);
    REQUIRE(wrap.SetPreferredExtent(100));
    REQUIRE(wrap.SetSpacing({4, 0}));
    wrap.SetLineAlignment(StackAlignment::Fill);
    REQUIRE(wrap.TryAddChild(first));
    REQUIRE(wrap.TryAddChild(second));
    REQUIRE(wrap.Prepass(1));
    REQUIRE(wrap.Arrange(Geometry::Root({200, 40}, {})));
    // slot 폭 = 30 / 60 × 196 = 98.
    CHECK(first->GetGeometry().size == Vec2(98, 10));
    CHECK(wrap_fit_ue_parity_tests_file::Origin(*second) == Vec2(102, 0));
    CHECK(second->GetGeometry().size == Vec2(98, 10));

    // 세로 Wrap에는 줄 정렬이 없다(UE와 같다).
    WrapStack column(allocator, StackDirection::Vertical);
    auto top = wrap_fit_ue_parity_tests_file::MakeFixedBox(allocator, 10, 30);
    REQUIRE(top && column.TryAddChild(top));
    column.SetLineAlignment(StackAlignment::End);
    REQUIRE(column.Prepass(1));
    REQUIRE(column.Arrange(Geometry::Root({50, 200}, {})));
    CHECK(wrap_fit_ue_parity_tests_file::Origin(*top) == Vec2(0, 0));
}

// 오른쪽→왼쪽은 slot 자리를 줄 길이 한도로 뒤집고 slot 안 padding은 뒤집지 않는다(UE
// FinalizeLine·AlignChild — 기준값 WrapRightToLeft).
TEST(UiFramework_WrapRightToLeftMirrorsSlotsNotPadding) {
    SystemAllocator allocator;
    auto item = wrap_fit_ue_parity_tests_file::MakeFixedBox(allocator, 30, 10);
    REQUIRE(item);

    WrapStack wrap(allocator);
    REQUIRE(wrap.SetPreferredExtent(100));
    wrap.SetFlowDirectionPreference(FlowDirectionPreference::RightToLeft);
    WrapSlot slot;
    slot.placement.padding = {4, 0, 0, 0};
    REQUIRE(wrap.TryAddSlot(item, slot));
    REQUIRE(wrap.Prepass(1));
    REQUIRE(wrap.Arrange(Geometry::Root({200, 40}, {})));
    // slot 폭 34, 자리 = 100 - 0 - 34 = 66, 왼쪽 padding 4는 그대로.
    CHECK(wrap_fit_ue_parity_tests_file::Origin(*item) == Vec2(70, 0));
}

// 축별 Fill은 그 축에 영역 / 배율을 주고 위치 0이다(UE SScaleBox HAlign_Fill — 기준값 FitAlign).
TEST(UiFramework_FitBoxFillAxisCoversArea) {
    SystemAllocator allocator;
    auto item = wrap_fit_ue_parity_tests_file::MakeFixedBox(allocator, 20, 20);
    REQUIRE(item);

    FitBox fit(allocator);
    fit.SetFit(FitMode::Fit);
    fit.SetAlignment(StackAlignment::Fill, StackAlignment::Center);
    REQUIRE(fit.TryAddChild(item));
    REQUIRE(fit.Prepass(1));
    REQUIRE(fit.Arrange(Geometry::Root({120, 60}, {})));
    // 배율 = min(6, 3) = 3, 가로 = 120 / 3 = 40.
    CHECK(item->GetGeometry().size == Vec2(40, 20));
    CHECK(wrap_fit_ue_parity_tests_file::Origin(*item) == Vec2(0, 0));
    CHECK(item->GetGeometry().layout.Apply({40, 20}) == Vec2(120, 60));

    // 연속 정렬로 돌아가면 Fill이 꺼진다.
    REQUIRE(fit.SetAlignment(Vec2(0, 0)));
    REQUIRE(fit.Arrange(Geometry::Root({120, 60}, {})));
    CHECK(item->GetGeometry().size == Vec2(20, 20));
}

// 배율 무시는 계산한 배율을 부모 배치 배율로 나눈다(UE SScaleBox IgnoreInheritedScale — 기준값
// FitIgnoreInheritedScale).
TEST(UiFramework_FitBoxIgnoreInheritedScaleDividesParentScale) {
    SystemAllocator allocator;
    auto item = wrap_fit_ue_parity_tests_file::MakeFixedBox(allocator, 20, 10);
    REQUIRE(item);

    FitBox fit(allocator);
    fit.SetFit(FitMode::User);
    REQUIRE(fit.SetUserScale(2));
    fit.SetIgnoreInheritedScale(true);
    REQUIRE(fit.TryAddChild(item));
    constexpr float WindowScale = 2;
    REQUIRE(fit.Prepass(WindowScale));
    CHECK(fit.GetDesiredSize() == Vec2(20, 10));
    AffineTransform2D window;
    window.m00 = WindowScale;
    window.m11 = WindowScale;
    REQUIRE(fit.Arrange(Geometry::Root({100, 60}, window)));
    // 절대 배율 = 창 2 × (사용자 2 / 창 2) = 2. 가운데 = (100 - 20) / 2 = 40 논리 = 80 물리.
    CHECK(wrap_fit_ue_parity_tests_file::Origin(*item) == Vec2(80, 50));
    CHECK(item->GetGeometry().layout.Apply({20, 10}) == Vec2(120, 70));
}

// 배율 무시는 None·Fill에도 1/부모 배율을 준다(UE SScaleBox::CustomPrepass — 기준값
// FitIgnoreInheritedModes).
TEST(UiFramework_FitBoxIgnoreInheritedScaleAppliesToNoneAndFill) {
    SystemAllocator allocator;
    auto item = wrap_fit_ue_parity_tests_file::MakeFixedBox(allocator, 40, 20);
    REQUIRE(item);

    FitBox fit(allocator);
    fit.SetFit(FitMode::None);
    fit.SetIgnoreInheritedScale(true);
    REQUIRE(fit.TryAddChild(item));
    constexpr float WindowScale = 2;
    REQUIRE(fit.Prepass(WindowScale));
    CHECK(fit.GetDesiredSize() == Vec2(20, 10));
    AffineTransform2D window;
    window.m00 = WindowScale;
    window.m11 = WindowScale;
    REQUIRE(fit.Arrange(Geometry::Root({100, 60}, window)));
    // 절대 배율 1. 가운데 = (100 - 20) / 2 = 40, (60 - 10) / 2 = 25 논리 = 80·50 물리.
    CHECK(wrap_fit_ue_parity_tests_file::Origin(*item) == Vec2(80, 50));
    CHECK(item->GetGeometry().layout.Apply({40, 20}) == Vec2(120, 70));

    // Fill은 영역 크기의 자식을 원점에 1/부모 배율로 둔다.
    fit.SetFit(FitMode::Fill);
    REQUIRE(fit.Prepass(WindowScale));
    REQUIRE(fit.Arrange(Geometry::Root({100, 60}, window)));
    CHECK(item->GetGeometry().size == Vec2(100, 60));
    CHECK(wrap_fit_ue_parity_tests_file::Origin(*item) == Vec2(0, 0));
    CHECK(item->GetGeometry().layout.Apply({100, 60}) == Vec2(100, 60));
}

// 사용자 배율에는 방향 제한을 쓰지 않는다(UE SScaleBox::ComputeContentScale — 기준값
// FitUserIgnoresDirection).
TEST(UiFramework_FitBoxUserScaleIgnoresDirection) {
    SystemAllocator allocator;
    auto item = wrap_fit_ue_parity_tests_file::MakeFixedBox(allocator, 40, 20);
    REQUIRE(item);

    FitBox fit(allocator);
    fit.SetFit(FitMode::User, FitDirection::ShrinkOnly);
    REQUIRE(fit.SetUserScale(1.5f));
    REQUIRE(fit.TryAddChild(item));
    REQUIRE(fit.Prepass(1));
    CHECK(fit.GetDesiredSize() == Vec2(60, 30));
    REQUIRE(fit.Arrange(Geometry::Root({100, 80}, {})));
    // 가운데 = (100 - 60) / 2 = 20, (80 - 30) / 2 = 25.
    CHECK(wrap_fit_ue_parity_tests_file::Origin(*item) == Vec2(20, 25));
    CHECK(item->GetGeometry().layout.Apply({40, 20}) == Vec2(80, 55));
}

// 가로 맞춤은 지난 배치의 배율만큼 늘어난 높이를 원한다(UE SScaleBox::ComputeDesiredSize — 기준값
// FitDesired).
TEST(UiFramework_FitBoxFitWidthDesiresScaledHeight) {
    SystemAllocator allocator;
    auto item = wrap_fit_ue_parity_tests_file::MakeFixedBox(allocator, 40, 20);
    REQUIRE(item);

    FitBox fit(allocator);
    fit.SetFit(FitMode::FitWidth);
    REQUIRE(fit.TryAddChild(item));
    REQUIRE(fit.Prepass(1));
    CHECK(fit.GetDesiredSize() == Vec2(40, 20));
    REQUIRE(fit.Arrange(Geometry::Root({200, 100}, {})));
    REQUIRE(fit.Prepass(1));
    CHECK(fit.GetDesiredSize() == Vec2(40, 100));
    // 같은 영역으로 다시 배치해도 배율·자식 크기는 그대로다.
    REQUIRE(fit.Arrange(Geometry::Root({200, 100}, {})));
    CHECK(item->GetGeometry().size == Vec2(40, 20));
    CHECK(item->GetGeometry().layout.Apply({40, 20}) == Vec2(200, 100));

    // 방식을 바꾸면 지난 배율을 버린다.
    fit.SetFit(FitMode::Fit);
    REQUIRE(fit.Prepass(1));
    CHECK(fit.GetDesiredSize() == Vec2(40, 20));
}

// 배치가 배율을 바꾼 뒤 다시 측정하기 전에 또 배치해도 자연 크기는 측정 때 배율로 되돌린다(배치
// 중 바뀐 배율로 나누면 맞추지 않는 축이 줄어든다).
TEST(UiFramework_FitBoxRearrangeBeforeMeasureKeepsNaturalSize) {
    SystemAllocator allocator;
    auto item = wrap_fit_ue_parity_tests_file::MakeFixedBox(allocator, 40, 20);
    REQUIRE(item);

    FitBox fit(allocator);
    fit.SetFit(FitMode::FitWidth);
    REQUIRE(fit.TryAddChild(item));
    REQUIRE(fit.Prepass(1));
    REQUIRE(fit.Arrange(Geometry::Root({200, 100}, {})));
    REQUIRE(fit.Arrange(Geometry::Root({200, 100}, {})));
    CHECK(item->GetGeometry().size == Vec2(40, 20));
    CHECK(item->GetGeometry().layout.Apply({40, 20}) == Vec2(200, 100));
}

} // namespace rocks::ui
