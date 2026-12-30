#include "TextContextTestSupport.h"

#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/FlowDirection.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Layout/StackPanel.h>
#include <UiFramework/Window/WindowTitleBarArea.h>

// 흐름 방향 상속(Docs/Design/UiToolkit/47-UeParityDump.ko.md 47.3.2절 — UE SWidget
// ComputeFlowDirection·GSlateFlowDirection)을 본다.

namespace rocks::ui {

namespace flow_direction_tests_file {

constexpr Vec2 RowSize{100, 20};

SharedPtr<Frame> MakeLeaf(Allocator& allocator, Vec2 size) noexcept {
    auto leaf = SharedPtr<Frame>::TryMake(allocator, allocator);
    if (!leaf) {
        return {};
    }

    leaf.Value()->SetDesiredSize(size);
    return leaf.Value();
}

SharedPtr<StackPanel> MakeRow(Allocator& allocator) noexcept {
    auto row = SharedPtr<StackPanel>::TryMake(allocator, allocator, StackDirection::Horizontal);
    return row ? row.Value() : SharedPtr<StackPanel>{};
}

// 시험 동안 지역 흐름 방향을 바꾸고 끝나면 되돌린다.
class LocalizedDirectionScope {
public:
    explicit LocalizedDirectionScope(FlowDirection direction) noexcept
        : previous_(GetLocalizedLayoutDirection()) {
        SetLocalizedLayoutDirection(direction);
    }

    ~LocalizedDirectionScope() noexcept {
        SetLocalizedLayoutDirection(previous_);
    }

    LocalizedDirectionScope(const LocalizedDirectionScope&) = delete;
    LocalizedDirectionScope& operator=(const LocalizedDirectionScope&) = delete;

private:
    FlowDirection previous_;
};

// 시험 동안 부모 없는 Inherit의 culture 따르기 설정을 바꾸고 끝나면 되돌린다.
class FollowCultureScope {
public:
    explicit FollowCultureScope(bool follows) noexcept
        : previous_(GetFlowDirectionFollowsCultureByDefault()) {
        SetFlowDirectionFollowsCultureByDefault(follows);
    }

    ~FollowCultureScope() noexcept {
        SetFlowDirectionFollowsCultureByDefault(previous_);
    }

    FollowCultureScope(const FollowCultureScope&) = delete;
    FollowCultureScope& operator=(const FollowCultureScope&) = delete;

private:
    bool previous_;
};

} // namespace flow_direction_tests_file

TEST(UiFramework_FlowDirectionInheritsIntoNestedStack) {
    SystemAllocator allocator;
    auto row = flow_direction_tests_file::MakeRow(allocator);
    auto inner = flow_direction_tests_file::MakeRow(allocator);
    auto first = flow_direction_tests_file::MakeLeaf(allocator, {20, 10});
    auto innerA = flow_direction_tests_file::MakeLeaf(allocator, {10, 10});
    auto innerB = flow_direction_tests_file::MakeLeaf(allocator, {15, 10});
    REQUIRE(row && inner && first && innerA && innerB);
    REQUIRE(row->TryAddSlot(first, Auto));
    REQUIRE(row->TryAddSlot(inner, Auto));
    REQUIRE(inner->TryAddSlot(innerA, Auto));
    REQUIRE(inner->TryAddSlot(innerB, Auto));
    row->SetFlowDirectionPreference(FlowDirectionPreference::RightToLeft);
    Application app(allocator);
    app.SetRoot(row);
    REQUIRE(app.UpdatePaintCache(Geometry::Root(flow_direction_tests_file::RowSize, {}), 1));
    // 오른쪽→왼쪽 stack은 자식 순서를 거꾸로 앞에서부터 놓는다(UE SBoxPanel — 남는 공간은 끝에
    // 남는다): inner(25)가 0, first(20)가 25다.
    CHECK(inner->GetGeometry().layout.tx == 0);
    CHECK(first->GetGeometry().layout.tx == 25);
    // inner는 Inherit라 같은 방향을 물려받아 자기 자식도 뒤집는다.
    CHECK(inner->ComputeFlowDirection() == FlowDirection::RightToLeft);
    CHECK(innerB->GetGeometry().layout.tx == 0);
    CHECK(innerA->GetGeometry().layout.tx == 15);
    // 자손이 고정 방향을 고르면 그 아래는 그 방향이다.
    inner->SetFlowDirectionPreference(FlowDirectionPreference::LeftToRight);
    REQUIRE(app.UpdatePaintCache(Geometry::Root(flow_direction_tests_file::RowSize, {}), 1));
    CHECK(innerA->GetGeometry().layout.tx == 0);
    CHECK(innerB->GetGeometry().layout.tx == 10);
}

TEST(UiFramework_FlowDirectionChangeRearrangesSubtree) {
    SystemAllocator allocator;
    auto row = flow_direction_tests_file::MakeRow(allocator);
    auto inner = flow_direction_tests_file::MakeRow(allocator);
    auto innerA = flow_direction_tests_file::MakeLeaf(allocator, {10, 10});
    auto innerB = flow_direction_tests_file::MakeLeaf(allocator, {15, 10});
    REQUIRE(row && inner && innerA && innerB);
    REQUIRE(row->TryAddSlot(inner, Fill(1)));
    REQUIRE(inner->TryAddSlot(innerA, Auto));
    REQUIRE(inner->TryAddSlot(innerB, Auto));
    Application app(allocator);
    app.SetRoot(row);
    REQUIRE(app.UpdatePaintCache(Geometry::Root(flow_direction_tests_file::RowSize, {}), 1));
    CHECK(innerA->GetGeometry().layout.tx == 0);
    CHECK(innerB->GetGeometry().layout.tx == 10);
    // 조상의 방향만 바꿔도 inner(자기 크기·자리는 그대로)의 자식이 다시 배치된다.
    row->SetFlowDirectionPreference(FlowDirectionPreference::RightToLeft);
    REQUIRE(app.UpdatePaintCache(Geometry::Root(flow_direction_tests_file::RowSize, {}), 1));
    CHECK(inner->GetGeometry().layout.tx == 0);
    CHECK(innerB->GetGeometry().layout.tx == 0);
    CHECK(innerA->GetGeometry().layout.tx == 15);
    row->SetFlowDirectionPreference(FlowDirectionPreference::Inherit);
    REQUIRE(app.UpdatePaintCache(Geometry::Root(flow_direction_tests_file::RowSize, {}), 1));
    CHECK(innerA->GetGeometry().layout.tx == 0);
    CHECK(innerB->GetGeometry().layout.tx == 10);
}

TEST(UiFramework_FlowDirectionFlipsOverlayAndFrameButNotSizeBox) {
    SystemAllocator allocator;
    auto row = flow_direction_tests_file::MakeRow(allocator);
    auto layers = SharedPtr<Overlay>::TryMake(allocator, allocator);
    auto frame = SharedPtr<Frame>::TryMake(allocator, allocator);
    auto box = SharedPtr<SizeBox>::TryMake(allocator, allocator);
    auto layered = flow_direction_tests_file::MakeLeaf(allocator, {10, 10});
    auto framed = flow_direction_tests_file::MakeLeaf(allocator, {10, 10});
    auto boxed = flow_direction_tests_file::MakeLeaf(allocator, {10, 10});
    REQUIRE(row && layers && frame && box && layered && framed && boxed);
    // 세 호스트가 각각 30 폭 칸을 받는다(0–30, 30–60, 60–90 — 오른쪽→왼쪽이면 거울 자리).
    const SlotPlacement startWithLeftPadding{.padding = {5, 0, 0, 0},
                                             .horizontal = StackAlignment::Start};
    REQUIRE(layered->SetSlotPlacement(startWithLeftPadding));
    REQUIRE(layers.Value()->TryAddChild(layered));
    REQUIRE(frame.Value()->Construct({.content = framed,
                                      .padding = {4, 0, 0, 0},
                                      .horizontalAlignment = StackAlignment::Start}));
    REQUIRE(boxed->SetSlotPlacement(startWithLeftPadding));
    REQUIRE(box.Value()->TryAddChild(boxed));
    REQUIRE(box.Value()->SetWidthOverride(30));
    const StackSlot cell{.rule = StackSizeRule::Fill, .weight = 1, .maxSize = 30};
    REQUIRE(row->TryAddSlot(layers.Value(), cell));
    REQUIRE(row->TryAddSlot(frame.Value(), cell));
    REQUIRE(row->TryAddSlot(box.Value(), Auto));
    Application app(allocator);
    app.SetRoot(row);
    REQUIRE(app.UpdatePaintCache(Geometry::Root({90, 20}, {}), 1));
    CHECK(layered->GetGeometry().layout.tx == 5);
    CHECK(framed->GetGeometry().layout.tx == 30 + 4);
    CHECK(boxed->GetGeometry().layout.tx == 60 + 5);
    row->SetFlowDirectionPreference(FlowDirectionPreference::RightToLeft);
    REQUIRE(app.UpdatePaintCache(Geometry::Root({90, 20}, {}), 1));
    // Overlay(SOverlay)·Frame(SBorder)는 여백 좌우와 Start·End를 바꾼다.
    CHECK(layers.Value()->GetGeometry().layout.tx == 60);
    CHECK(layered->GetGeometry().layout.tx == 60 + 30 - 5 - 10);
    CHECK(frame.Value()->GetGeometry().layout.tx == 30);
    CHECK(framed->GetGeometry().layout.tx == 30 + 30 - 4 - 10);
    // SizeBox(SBox)는 흐름 방향을 읽지 않는다.
    CHECK(box.Value()->GetGeometry().layout.tx == 0);
    CHECK(boxed->GetGeometry().layout.tx == 5);
}

TEST(UiFramework_FlowDirectionWindowTitleBarAreaDoesNotFlip) {
    SystemAllocator allocator;
    auto row = flow_direction_tests_file::MakeRow(allocator);
    auto area = SharedPtr<WindowTitleBarArea>::TryMake(allocator, allocator);
    auto title = flow_direction_tests_file::MakeLeaf(allocator, {10, 10});
    REQUIRE(row && area && title);
    REQUIRE(area.Value()->Construct(
        {.content = title, .padding = {4, 0, 0, 0}, .horizontalAlignment = StackAlignment::Start}));
    REQUIRE(row->TryAddSlot(area.Value(), Fill(1)));
    row->SetFlowDirectionPreference(FlowDirectionPreference::RightToLeft);
    Application app(allocator);
    app.SetRoot(row);
    REQUIRE(app.UpdatePaintCache(Geometry::Root(flow_direction_tests_file::RowSize, {}), 1));
    // UE SWindowTitleBarArea처럼 오른쪽→왼쪽 아래에서도 여백·정렬을 뒤집지 않는다.
    CHECK(title->GetGeometry().layout.tx == 4);
}

TEST(UiFramework_FlowDirectionCultureFollowsLocalizedDirection) {
    SystemAllocator allocator;
    auto row = flow_direction_tests_file::MakeRow(allocator);
    auto inner = flow_direction_tests_file::MakeRow(allocator);
    REQUIRE(row && inner);
    REQUIRE(row->TryAddSlot(inner, Fill(1)));
    CHECK(GetLocalizedLayoutDirection() == FlowDirection::LeftToRight);
    CHECK(row->ComputeFlowDirection() == FlowDirection::LeftToRight);
    CHECK(!GetFlowDirectionFollowsCultureByDefault());
    {
        flow_direction_tests_file::LocalizedDirectionScope scope(FlowDirection::RightToLeft);
        // UE처럼 부모 없는 Inherit는 기본으로 culture를 따르지
        // 않는다(Slate.ShouldFollowCultureByDefault 0 — SlateInvalidationRoot.cpp 385–389행).
        CHECK(row->ComputeFlowDirection() == FlowDirection::LeftToRight);
        CHECK(inner->ComputeFlowDirection() == FlowDirection::LeftToRight);
        {
            flow_direction_tests_file::FollowCultureScope follow(true);
            CHECK(row->ComputeFlowDirection() == FlowDirection::RightToLeft);
            CHECK(inner->ComputeFlowDirection() == FlowDirection::RightToLeft);
        }

        CHECK(row->ComputeFlowDirection() == FlowDirection::LeftToRight);
        // Culture를 명시하면 설정과 관계없이 culture 방향이다.
        row->SetFlowDirectionPreference(FlowDirectionPreference::Culture);
        CHECK(inner->ComputeFlowDirection() == FlowDirection::RightToLeft);
        row->SetFlowDirectionPreference(FlowDirectionPreference::LeftToRight);
        CHECK(inner->ComputeFlowDirection() == FlowDirection::LeftToRight);
        inner->SetFlowDirectionPreference(FlowDirectionPreference::Culture);
        CHECK(inner->ComputeFlowDirection() == FlowDirection::RightToLeft);
        CHECK(inner->GetFlowDirectionPreference() == FlowDirectionPreference::Culture);
    }

    CHECK(GetLocalizedLayoutDirection() == FlowDirection::LeftToRight);
    CHECK(inner->ComputeFlowDirection() == FlowDirection::LeftToRight);
}

// 화면 언어가 오른쪽부터 쓰는 언어면 Application이 배치 방향을 알린다(Localization 9.4a절).
// 공급자가 다른 두 창은 서로의 방향에 물들지 않는다.
TEST(UiFramework_FlowDirectionFollowsTheTextContext) {
    SystemAllocator allocator;
    const flow_direction_tests_file::LocalizedDirectionScope restore(FlowDirection::LeftToRight);
    SwitchingTextContextProvider provider(allocator);
    SwitchingTextContextProvider english(allocator);
    auto row = flow_direction_tests_file::MakeRow(allocator);
    auto first = flow_direction_tests_file::MakeLeaf(allocator, {10, 10});
    auto second = flow_direction_tests_file::MakeLeaf(allocator, {15, 10});
    auto otherRow = flow_direction_tests_file::MakeRow(allocator);
    auto otherLeaf = flow_direction_tests_file::MakeLeaf(allocator, {10, 10});
    REQUIRE(row && first && second && otherRow && otherLeaf);
    REQUIRE(row->TryAddSlot(first, Auto));
    REQUIRE(row->TryAddSlot(second, Auto));
    REQUIRE(otherRow->TryAddSlot(otherLeaf, Auto));
    row->SetFlowDirectionPreference(FlowDirectionPreference::Culture);
    otherRow->SetFlowDirectionPreference(FlowDirectionPreference::Culture);
    Application app(allocator);
    app.SetTextContextProvider(&provider);
    app.SetRoot(row);
    Application other(allocator);
    other.SetTextContextProvider(&english);
    other.SetRoot(otherRow);
    const Geometry geometry = Geometry::Root(flow_direction_tests_file::RowSize, {});
    REQUIRE(app.UpdatePaintCache(geometry, 1));
    REQUIRE(other.UpdatePaintCache(geometry, 1));
    CHECK(first->GetGeometry().layout.tx == 0);
    CHECK(second->GetGeometry().layout.tx == 10);

    // 오른쪽→왼쪽 stack은 자식을 거꾸로 앞에서부터 놓는다(남는 공간은 끝에 남는다).
    provider.Set(MakeTestTextContext("ar", {}));
    for (int frame = 0; frame < 2; ++frame) {
        REQUIRE(app.UpdatePaintCache(geometry, 1));
        CHECK(first->GetGeometry().layout.tx == 15);
        CHECK(second->GetGeometry().layout.tx == 0);
        REQUIRE(other.UpdatePaintCache(geometry, 1));
        CHECK(otherLeaf->GetGeometry().layout.tx == 0);
    }

    provider.Set(MakeTestTextContext("ko", {}));
    REQUIRE(app.UpdatePaintCache(geometry, 1));
    CHECK(first->GetGeometry().layout.tx == 0);
    CHECK(second->GetGeometry().layout.tx == 10);

    // 공급자를 떼면 기본 방향으로 돌아간다. 문맥이 없던 Application은 값을 건드리지 않는다. 시험
    // 실행기가 걸어 둔 기본 공급자는 이 동안 가린다.
    const TextContextProviderScope none(nullptr);
    provider.Set(MakeTestTextContext("he", {}));
    REQUIRE(app.UpdatePaintCache(geometry, 1));
    CHECK(first->GetGeometry().layout.tx == 15);
    app.SetTextContextProvider(nullptr);
    CHECK(GetLocalizedLayoutDirection() == FlowDirection::LeftToRight);
    REQUIRE(app.UpdatePaintCache(geometry, 1));
    CHECK(first->GetGeometry().layout.tx == 0);
    SetLocalizedLayoutDirection(FlowDirection::RightToLeft);
    REQUIRE(app.UpdatePaintCache(geometry, 1));
    CHECK(GetLocalizedLayoutDirection() == FlowDirection::RightToLeft);
}

TEST(UiFramework_FlowDirectionReparentRearrangesSameGeometry) {
    SystemAllocator allocator;
    auto ltr = flow_direction_tests_file::MakeRow(allocator);
    auto rtl = flow_direction_tests_file::MakeRow(allocator);
    auto root = SharedPtr<Overlay>::TryMake(allocator, allocator);
    auto moved = flow_direction_tests_file::MakeRow(allocator);
    auto a = flow_direction_tests_file::MakeLeaf(allocator, {10, 10});
    auto b = flow_direction_tests_file::MakeLeaf(allocator, {15, 10});
    REQUIRE(ltr && rtl && root && moved && a && b);
    rtl->SetFlowDirectionPreference(FlowDirectionPreference::RightToLeft);
    // 두 행은 Overlay에서 같은 자리를 채우므로 옮긴 행은 같은 기하를 받는다(기하 비교로는 다시
    // 배치되지 않는 경우).
    REQUIRE(root.Value()->TryAddChild(ltr));
    REQUIRE(root.Value()->TryAddChild(rtl));
    REQUIRE(ltr->TryAddSlot(moved, Fill(1)));
    REQUIRE(moved->TryAddSlot(a, Auto));
    REQUIRE(moved->TryAddSlot(b, Auto));
    Application app(allocator);
    app.SetRoot(root.Value());
    REQUIRE(app.UpdatePaintCache(Geometry::Root(flow_direction_tests_file::RowSize, {}), 1));
    const Geometry before = moved->GetGeometry();
    CHECK(a->GetGeometry().layout.tx == 0);
    CHECK(b->GetGeometry().layout.tx == 10);
    // 오른쪽→왼쪽 부모로 옮기면 moved는 위치만 바뀌어도 자기 자식을 거꾸로 놓아야 한다.
    REQUIRE(ltr->RemoveChild(*moved));
    REQUIRE(rtl->TryAddSlot(moved, Fill(1)));
    REQUIRE(app.UpdatePaintCache(Geometry::Root(flow_direction_tests_file::RowSize, {}), 1));
    CHECK(moved->GetGeometry() == before);
    CHECK(moved->ComputeFlowDirection() == FlowDirection::RightToLeft);
    CHECK(b->GetGeometry().layout.tx == 0);
    CHECK(a->GetGeometry().layout.tx == 15);
}

TEST(UiFramework_FlowDirectionFromDeclarativeArgs) {
    SystemAllocator allocator;
    auto first = flow_direction_tests_file::MakeLeaf(allocator, {20, 10});
    auto second = flow_direction_tests_file::MakeLeaf(allocator, {10, 10});
    REQUIRE(first && second);
    ElementBuildScope scope(allocator);
    const StackPanel::SlotArgs slots[] = {{.content = first}, {.content = second}};
    auto row = Build<HorizontalStack>(
        {.slots = slots, .common = {.flowDirection = FlowDirectionPreference::RightToLeft}});
    REQUIRE(row);
    CHECK(row.Value()->GetFlowDirectionPreference() == FlowDirectionPreference::RightToLeft);
    Application app(allocator);
    app.SetRoot(row.Value().AsSharedPtr());
    REQUIRE(app.UpdatePaintCache(Geometry::Root(flow_direction_tests_file::RowSize, {}), 1));
    CHECK(second->GetGeometry().layout.tx == 0);
    CHECK(first->GetGeometry().layout.tx == 10);
}

} // namespace rocks::ui
