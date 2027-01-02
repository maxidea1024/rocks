#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/Splitter.h>

// 분할 막대 시험이다(Docs/Design/UiToolkit 26.4절 — UE SSplitter): 비율 배치·정수 위치, 내용 크기
// 칸, 접힌 칸, 최소에서 빌리기, 손잡이 판정·커서, 세 크기 조절 모드 끌기, 최소 막힘 재분배, 크기
// 콜백(값을 바꾸지 않음), 끝 콜백, 두 번 누르기 최대 크기.

namespace rocks::ui {

namespace {

constexpr float SplitterTestHeight = 100.0f;

bool SplitterNear(float a, float b) noexcept {
    return math::Abs(a - b) <= 0.01f;
}

struct SplitterBench {
    explicit SplitterBench(Allocator& allocator) noexcept : app(allocator) {
    }

    Result<SharedPtr<Frame>> Pane(Allocator& allocator, Vec2 desired = {}) noexcept {
        auto frame = SharedPtr<Frame>::TryMake(allocator, allocator);
        if (frame) {
            frame.Value()->SetDesiredSize(desired);
        }

        return frame;
    }

    Result<void> Layout(float width) noexcept {
        app.SetRoot(splitter);
        auto updated = app.UpdatePaintCache(Geometry::Root({width, SplitterTestHeight}, {}), 1);
        return updated ? Result<void>::Success() : Result<void>::Failure(updated.Error());
    }

    void Pointer(PointerEventType type, float x, uint8 clicks = 1) noexcept {
        (void)app.RoutePointer(
            {.type = type, .position = {x, SplitterTestHeight * 0.5f}, .clickCount = clicks});
    }

    Application app;
    SharedPtr<Splitter> splitter;
};

// 넓이가 일정한 부품이다. 폭이 좁으면 그만큼 높다.
class AreaPane final : public Element {
public:
    AreaPane(Allocator& allocator, float area) noexcept : Element(allocator), area_(area) {
    }

    Vec2 ComputeDesiredSize(float) const noexcept override {
        return {area_, 1.0f};
    }

    Vec2 MeasureForWidth(float width) noexcept override {
        return {width, area_ / width};
    }

private:
    float area_ = 0.0f;
};

} // namespace

// 폭에 맞춘 높이는 칸마다 배치될 폭에서 잰 높이 중 가장 큰 것이다. 접힌 칸은 재지 않는다.
TEST(UiFramework_SplitterMeasuresSlotsAtTheirWidths) {
    SystemAllocator allocator;
    SplitterBench bench(allocator);
    auto made = SharedPtr<Splitter>::TryMake(allocator, allocator);
    auto narrow = SharedPtr<AreaPane>::TryMake(allocator, allocator, 1000.0f);
    auto wide = SharedPtr<AreaPane>::TryMake(allocator, allocator, 1000.0f);
    REQUIRE(made && narrow && wide);
    bench.splitter = made.Value();
    Splitter& split = *bench.splitter;
    REQUIRE(split.AddSlot(narrow.Value(), {.value = 1}));
    REQUIRE(split.AddSlot(wide.Value(), {.value = 3}));
    REQUIRE(bench.Layout(405));
    // 손잡이 5를 뺀 400을 100과 300으로 나눈다.
    CHECK(SplitterNear(split.MeasureForWidth(405).y, 10.0f));
    CHECK(SplitterNear(split.MeasureForWidth(205).y, 20.0f));
    narrow.Value()->SetVisibility(Visibility::Collapsed);
    REQUIRE(bench.Layout(405));
    CHECK(SplitterNear(split.MeasureForWidth(500).y, 2.0f));

    // 세로 막대는 폭으로 재지 않는다.
    narrow.Value()->SetVisibility(Visibility::Visible);
    split.SetOrientation(StackDirection::Vertical);
    REQUIRE(bench.Layout(405));
    CHECK(split.MeasureForWidth(205) == split.GetDesiredSize());
    bench.app.SetRoot({});
}

// 칸의 규칙을 바꾸면 내용 크기와 나눈 몫을 오간다. 몫과 이웃 칸의 값은 그대로다.
TEST(UiFramework_SplitterChangesSlotSizing) {
    SystemAllocator allocator;
    SplitterBench bench(allocator);
    auto made = SharedPtr<Splitter>::TryMake(allocator, allocator);
    auto first = bench.Pane(allocator, {40, 10});
    auto second = bench.Pane(allocator);
    REQUIRE(made && first && second);
    bench.splitter = made.Value();
    Splitter& split = *bench.splitter;
    REQUIRE(split.AddSlot(first.Value(), {.value = 1}));
    REQUIRE(split.AddSlot(second.Value(), {.value = 3}));
    REQUIRE(split.SetSlotSizing(0, SplitterSizeRule::SizeToContent, 0));
    REQUIRE(bench.Layout(405));
    CHECK(SplitterNear(split.SlotLength(0), 40.0f) && SplitterNear(split.SlotLength(1), 360.0f));

    REQUIRE(split.SetSlotSizing(0, SplitterSizeRule::FractionOfParent, 0));
    REQUIRE(bench.Layout(405));
    CHECK(SplitterNear(split.SlotLength(0), 100.0f) && SplitterNear(split.SlotLength(1), 300.0f));
    REQUIRE(split.SetSlotSizing(0, SplitterSizeRule::FractionOfParent, 150));
    REQUIRE(bench.Layout(405));
    CHECK(SplitterNear(split.SlotLength(0), 150.0f));

    CHECK(split.SetSlotSizing(2, SplitterSizeRule::SizeToContent, 0).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(split.SetSlotSizing(0, SplitterSizeRule::SizeToContent, -1).Error() ==
          ErrorCode::InvalidArgument);
    bench.app.SetRoot({});
}

TEST(UiFramework_SplitterLaysOutFractionsContentAndCollapsedSlots) {
    SystemAllocator allocator;
    SplitterBench bench(allocator);
    auto made = SharedPtr<Splitter>::TryMake(allocator, allocator);
    auto a = bench.Pane(allocator);
    auto b = bench.Pane(allocator);
    auto c = bench.Pane(allocator);
    REQUIRE(made && a && b && c);
    bench.splitter = made.Value();
    Splitter& split = *bench.splitter;
    REQUIRE(split.AddSlot(a.Value(), {.value = 1}));
    REQUIRE(split.AddSlot(b.Value(), {.value = 1}));
    REQUIRE(split.AddSlot(c.Value(), {.value = 2}));
    // 손잡이 둘(5 + 5)을 뺀 395를 1:1:2로 나눈다. 위치는 정수로 쌓는다(UE RoundToInt).
    REQUIRE(bench.Layout(405));
    CHECK(SplitterNear(split.SlotLength(0), 98.75f) && SplitterNear(split.SlotLength(2), 197.5f));
    CHECK(b.Value()->GetGeometry().render.Apply({}).x == 104.0f);
    CHECK(c.Value()->GetGeometry().render.Apply({}).x == 208.0f);
    // 내용 크기 칸은 원하는 크기이고 나머지가 비율 칸이다.
    auto content = bench.Pane(allocator, {50, 10});
    REQUIRE(content);
    REQUIRE(split.AddSlot(content.Value(), {.sizeRule = SplitterSizeRule::SizeToContent}));
    REQUIRE(bench.Layout(405));
    CHECK(SplitterNear(split.SlotLength(3), 50.0f));
    CHECK(SplitterNear(split.SlotLength(0), (405.0f - 15.0f - 50.0f) / 4.0f));
    // 접힌 칸은 0이고 손잡이도 없다.
    b.Value()->SetVisibility(Visibility::Collapsed);
    REQUIRE(bench.Layout(405));
    CHECK(split.SlotLength(1) == 0.0f);
    CHECK(SplitterNear(split.SlotLength(0), (405.0f - 10.0f - 50.0f) / 3.0f));
    bench.app.SetRoot({});
}

TEST(UiFramework_SplitterStealsSpaceForMinimumSizes) {
    SystemAllocator allocator;
    SplitterBench bench(allocator);
    auto made = SharedPtr<Splitter>::TryMake(allocator, allocator);
    auto a = bench.Pane(allocator);
    auto b = bench.Pane(allocator);
    REQUIRE(made && a && b);
    bench.splitter = made.Value();
    REQUIRE(bench.splitter->AddSlot(a.Value(), {.value = 9}));
    REQUIRE(bench.splitter->AddSlot(b.Value(), {.value = 1, .minSize = 100}));
    // 205 - 5 = 200: 뒤 칸 몫 20이 최소 100에 막혀 앞 칸에서 80을 빌린다.
    REQUIRE(bench.Layout(205));
    CHECK(SplitterNear(bench.splitter->SlotLength(1), 100.0f));
    CHECK(SplitterNear(bench.splitter->SlotLength(0), 100.0f));
    // 최소 칸 길이(20)는 칸 최소가 없어도 지킨다(UE ClampChild 결함 보완): 몫 0인 셋째 칸이 20을
    // 앞 비율 칸에서 빌린다(b는 최소라 a가 낸다).
    auto c = bench.Pane(allocator);
    REQUIRE(c);
    REQUIRE(bench.splitter->AddSlot(c.Value(), {.value = 0}));
    REQUIRE(bench.Layout(210));
    CHECK(SplitterNear(bench.splitter->SlotLength(2), 20.0f));
    CHECK(SplitterNear(bench.splitter->SlotLength(1), 100.0f));
    CHECK(SplitterNear(bench.splitter->SlotLength(0), 80.0f));
    bench.app.SetRoot({});
}

TEST(UiFramework_SplitterDragsHandlesInEachResizeMode) {
    SystemAllocator allocator;
    // FixedPosition: 손잡이 바로 뒤 칸이 받는다. 끌기 중 커서·올림 손잡이, 놓으면 끝 콜백.
    {
        SplitterBench bench(allocator);
        auto made = SharedPtr<Splitter>::TryMake(allocator, allocator);
        auto a = bench.Pane(allocator);
        auto b = bench.Pane(allocator);
        auto c = bench.Pane(allocator);
        REQUIRE(made && a && b && c);
        bench.splitter = made.Value();
        Splitter& split = *bench.splitter;
        REQUIRE(split.AddSlot(a.Value()));
        REQUIRE(split.AddSlot(b.Value()));
        REQUIRE(split.AddSlot(c.Value(), {.value = 2}));
        int finished = 0;
        split.SetOnFinishedResizing(Delegate<void()>::CreateLambda([&]() noexcept { ++finished; }));
        REQUIRE(bench.Layout(405));
        bench.Pointer(PointerEventType::Move, 101);
        CHECK(split.HoveredHandle() && split.HoveredHandle().Value() == 0);
        CHECK(bench.app.QueryMouseCursor({101, 50}) == input::MouseCursor::ResizeHorizontal);
        // 손잡이 가운데(101.5)를 눌러 121까지 = 19.5(끄는 동안 누른 자리와의 차이를 유지한다).
        bench.Pointer(PointerEventType::Down, 101.5f);
        CHECK(split.IsResizing());
        bench.Pointer(PointerEventType::Move, 121);
        REQUIRE(bench.Layout(405));
        CHECK(SplitterNear(split.SlotLength(0), 118.25f));
        CHECK(SplitterNear(split.SlotLength(1), 79.25f));
        CHECK(SplitterNear(split.SlotLength(2), 197.5f));
        bench.Pointer(PointerEventType::Up, 121);
        CHECK(!split.IsResizing() && finished == 1);
        // 배치를 끼우지 않은 끌기(capture 유지)를 놓으면 놓은 자리의 손잡이로 올림 표시를 다시
        // 정한다(위 Layout은 루트를 다시 붙여 capture를 풀었다).
        bench.Pointer(PointerEventType::Down, 121);
        REQUIRE(split.IsResizing());
        bench.Pointer(PointerEventType::Up, 121);
        CHECK(!split.IsResizing() && finished == 2);
        CHECK(split.HoveredHandle() && split.HoveredHandle().Value() == 0);
        // 취소도 끌기를 끝내고 끝 콜백을 한 번 부른다(capture를 놓고 올림 표시는 지운다).
        bench.Pointer(PointerEventType::Down, 121);
        REQUIRE(split.IsResizing());
        bench.Pointer(PointerEventType::Cancel, 121);
        CHECK(!split.IsResizing() && finished == 3 && !split.HoveredHandle());
        CHECK(!bench.app.HasAnyPointerCapture());
        bench.app.SetRoot({});
    }

    // 손잡이 가운데가 아닌 자리(판정 띠 안 +2)를 눌러도 첫 이동에 뛰지 않고 차이를 유지한다(Rocks).
    {
        SplitterBench bench(allocator);
        auto made = SharedPtr<Splitter>::TryMake(allocator, allocator);
        auto a = bench.Pane(allocator);
        auto b = bench.Pane(allocator);
        REQUIRE(made && a && b);
        bench.splitter = made.Value();
        Splitter& split = *bench.splitter;
        REQUIRE(split.AddSlot(a.Value()));
        REQUIRE(split.AddSlot(b.Value()));
        REQUIRE(bench.Layout(205));
        const float start = split.SlotLength(0);
        bench.Pointer(PointerEventType::Down, 101.5f);
        REQUIRE(split.IsResizing());
        bench.Pointer(PointerEventType::Move, 111.5f);
        REQUIRE(bench.Layout(205));
        CHECK(SplitterNear(split.SlotLength(0), start + 10.0f));
        bench.Pointer(PointerEventType::Up, 111.5f);
        bench.app.SetRoot({});
    }

    // Fill: 뒤 칸 모두에 고르게, 최소에 막힌 몫은 다른 칸이 받는다.
    {
        SplitterBench bench(allocator);
        auto made = SharedPtr<Splitter>::TryMake(allocator, allocator);
        auto a = bench.Pane(allocator);
        auto b = bench.Pane(allocator);
        auto c = bench.Pane(allocator);
        REQUIRE(made && a && b && c);
        bench.splitter = made.Value();
        Splitter& split = *bench.splitter;
        split.SetResizeMode(SplitterResizeMode::Fill);
        REQUIRE(split.AddSlot(a.Value()));
        REQUIRE(split.AddSlot(b.Value(), {.minSize = 90}));
        REQUIRE(split.AddSlot(c.Value()));
        // 310 - 10 = 300 → 100씩. 손잡이 0을 +30: 뒤 둘이 15씩 내려다 b가 90에서 막혀 남은 몫을
        // 다시 나눈다 — 나누기는 뒤 칸 수만큼만 돌아(UE) 2.5가 남고 앞 칸이 그만큼 덜 는다.
        REQUIRE(bench.Layout(310));
        bench.Pointer(PointerEventType::Down, 102.5f);
        bench.Pointer(PointerEventType::Move, 132.5f);
        REQUIRE(bench.Layout(310));
        CHECK(SplitterNear(split.SlotLength(0), 127.5f));
        CHECK(SplitterNear(split.SlotLength(1), 90.0f));
        CHECK(SplitterNear(split.SlotLength(2), 82.5f));
        bench.Pointer(PointerEventType::Up, 132.5f);
        bench.app.SetRoot({});
    }

    // FixedSize: 마지막 조절 가능 칸이 받는다.
    {
        SplitterBench bench(allocator);
        auto made = SharedPtr<Splitter>::TryMake(allocator, allocator);
        auto a = bench.Pane(allocator);
        auto b = bench.Pane(allocator);
        auto c = bench.Pane(allocator);
        REQUIRE(made && a && b && c);
        bench.splitter = made.Value();
        Splitter& split = *bench.splitter;
        split.SetResizeMode(SplitterResizeMode::FixedSize);
        REQUIRE(split.AddSlot(a.Value()));
        REQUIRE(split.AddSlot(b.Value()));
        REQUIRE(split.AddSlot(c.Value()));
        REQUIRE(bench.Layout(310));
        bench.Pointer(PointerEventType::Down, 102.5f);
        bench.Pointer(PointerEventType::Move, 122.5f);
        REQUIRE(bench.Layout(310));
        CHECK(SplitterNear(split.SlotLength(0), 120.0f));
        CHECK(SplitterNear(split.SlotLength(1), 100.0f));
        CHECK(SplitterNear(split.SlotLength(2), 80.0f));
        bench.Pointer(PointerEventType::Up, 122.5f);
        bench.app.SetRoot({});
    }
}

TEST(UiFramework_SplitterReportsResizesAndHonorsMaxSlotSize) {
    SystemAllocator allocator;
    SplitterBench bench(allocator);
    auto made = SharedPtr<Splitter>::TryMake(allocator, allocator);
    auto a = bench.Pane(allocator);
    auto b = bench.Pane(allocator);
    REQUIRE(made && a && b);
    bench.splitter = made.Value();
    Splitter& split = *bench.splitter;
    // 크기 콜백이 묶이면 값을 바꾸지 않고 새 몫을 알린다(앱이 값을 든다).
    float reported = 0;
    REQUIRE(split.AddSlot(a.Value(), {.onResized = Delegate<void(float)>::CreateLambda(
                                          [&](float value) noexcept { reported = value; })}));
    REQUIRE(split.AddSlot(b.Value()));
    REQUIRE(bench.Layout(205));
    bench.Pointer(PointerEventType::Down, 102);
    bench.Pointer(PointerEventType::Move, 122.5f);
    bench.Pointer(PointerEventType::Up, 122.5f);
    CHECK(SplitterNear(reported, 1.2f) && split.SlotValue(0) == 1.0f);
    // 두 번 누르기는 묶인 최대 크기로 앞 칸을 맞춘다. 지금 a 1 : b 0.8 → a 111.1, 손잡이는
    // 111.1–116이다. 60으로 맞추면 몫은 1.8 × 60 / 200 = 0.54다.
    split.SetOnGetMaxSlotSize(Splitter::MaxSlotSizeQuery::CreateLambda(
        [](usize) noexcept -> Optional<Vec2> { return Vec2{60, 0}; }));
    REQUIRE(bench.Layout(205));
    bench.Pointer(PointerEventType::Down, 113.5f, 2);
    CHECK(SplitterNear(reported, 0.54f));
    // 판정 밖 누름은 손잡이가 아니다.
    bench.Pointer(PointerEventType::Down, 10);
    CHECK(!split.IsResizing());
    bench.app.SetRoot({});
}

// 독립 모드(Docs/Design/UiToolkit 26.4절 — Rocks 확장, UE ESplitterResizeMode에 없음): 크기
// 콜백이 있는 내용 크기 칸만 자기 끝 손잡이를 갖고(마지막 칸 포함), 끌면 그 칸만 바뀌고 뒤 칸은
// 너비 그대로 옮겨 간다. 비율 칸·콜백 없는 칸·접힌 칸에는 손잡이가 없다.
TEST(UiFramework_SplitterIndependentResizesOnlyItsOwnSlot) {
    SystemAllocator allocator;
    SplitterBench bench(allocator);
    auto made = SharedPtr<Splitter>::TryMake(allocator, allocator);
    auto a = bench.Pane(allocator, {100, 10});
    auto b = bench.Pane(allocator, {80, 10});
    auto fixed = bench.Pane(allocator, {60, 10});
    auto fraction = bench.Pane(allocator);
    REQUIRE(made && a && b && fixed && fraction);
    bench.splitter = made.Value();
    Splitter& split = *bench.splitter;
    split.SetResizeMode(SplitterResizeMode::Independent);
    float aLength = 0;
    float bLength = 0;
    const auto resize = [](SharedPtr<Frame> pane, float& stored) noexcept {
        return Delegate<void(float)>::CreateLambda([pane, &stored](float length) noexcept {
            stored = length;
            pane->SetDesiredSize({length, 10});
        });
    };
    REQUIRE(split.AddSlot(a.Value(), {.sizeRule = SplitterSizeRule::SizeToContent,
                                      .onResized = resize(a.Value(), aLength)}));
    REQUIRE(split.AddSlot(b.Value(), {.sizeRule = SplitterSizeRule::SizeToContent,
                                      .onResized = resize(b.Value(), bLength)}));
    REQUIRE(split.AddSlot(fixed.Value(), {.sizeRule = SplitterSizeRule::SizeToContent}));
    REQUIRE(split.AddSlot(fraction.Value()));
    REQUIRE(bench.Layout(600));
    const float bStart = split.SlotOffset(1);

    // 첫 칸 손잡이를 30 끌면 첫 칸만 130이 되고 둘째 칸은 너비 그대로 옮겨 간다.
    const float handle = split.SlotOffset(0) + split.SlotLength(0) + 1.0f;
    bench.Pointer(PointerEventType::Down, handle);
    REQUIRE(split.IsResizing());
    bench.Pointer(PointerEventType::Move, handle + 30);
    bench.Pointer(PointerEventType::Up, handle + 30);
    REQUIRE(bench.Layout(600));
    CHECK(SplitterNear(aLength, 130) && bLength == 0);
    CHECK(SplitterNear(split.SlotLength(1), 80) && SplitterNear(split.SlotOffset(1), bStart + 30));

    // 둘째 칸 끝 손잡이도 있다(마지막 조절 칸 — 뒤 칸이 없어도). 콜백 없는 칸·비율 칸 끝에는 없다.
    const float bHandle = split.SlotOffset(1) + split.SlotLength(1) + 1.0f;
    bench.Pointer(PointerEventType::Move, bHandle);
    CHECK(split.HoveredHandle() && split.HoveredHandle().Value() == 1);
    const float fixedHandle = split.SlotOffset(2) + split.SlotLength(2) + 1.0f;
    bench.Pointer(PointerEventType::Move, fixedHandle);
    CHECK(!split.HoveredHandle());

    // 접힌 칸은 손잡이가 없다.
    a.Value()->SetVisibility(Visibility::Collapsed);
    REQUIRE(bench.Layout(600));
    bench.Pointer(PointerEventType::Move, split.SlotOffset(1) + split.SlotLength(1) + 1.0f);
    CHECK(split.HoveredHandle() && split.HoveredHandle().Value() == 1);
    bench.app.SetRoot({});
}

// 바깥 칸 값·공유 올림 손잡이다(35.2절 d3a1): 한 분할 막대를 끌면 onResized로 바깥 값이 바뀌고,
// 같은 값을 읽는 다른 막대도 다음 배치에서 같은 위치가 된다. 올림 판정은 알림으로 나가고 강조는
// 바깥 값을 따른다.
TEST(UiFramework_SplitterSharesSlotValuesAndHoverThroughSources) {
    SystemAllocator allocator;
    float shared = 0.5f;
    Optional<usize> sharedHover;
    int hoverReports = 0;
    const auto build = [&](SplitterBench& bench) noexcept -> bool {
        auto made = SharedPtr<Splitter>::TryMake(allocator, allocator);
        auto a = bench.Pane(allocator);
        auto b = bench.Pane(allocator);
        if (!made || !a || !b) {
            return false;
        }

        bench.splitter = made.Value();
        Splitter& split = *bench.splitter;
        if (!split.AddSlot(a.Value(), {.onResized = Delegate<void(float)>::CreateLambda(
                                           [](float) noexcept {})}) ||
            !split.AddSlot(b.Value(), {.onResized = Delegate<void(float)>::CreateLambda(
                                           [&shared](float value) noexcept { shared = value; })})) {
            return false;
        }

        split.SetHoveredHandleSource(Delegate<Optional<usize>()>::CreateLambda(
            [&sharedHover]() noexcept { return sharedHover; }));
        split.SetOnHoveredHandleChanged(
            Delegate<void(Optional<usize>)>::CreateLambda([&](Optional<usize> handle) noexcept {
                sharedHover = handle;
                ++hoverReports;
            }));
        return static_cast<bool>(split.SetSlotValueSource(
                   1, Delegate<float()>::CreateLambda([&shared]() noexcept { return shared; }))) &&
               static_cast<bool>(split.SetSlotValueSource(
                   0, Delegate<float()>::CreateLambda(
                          [&shared]() noexcept { return 1.0f - shared; })));
    };

    SplitterBench first(allocator);
    SplitterBench second(allocator);
    REQUIRE(build(first));
    REQUIRE(build(second));
    REQUIRE(first.Layout(200));
    CHECK(SplitterNear(first.splitter->SlotValue(1), 0.5f));
    const float before = first.splitter->SlotOffset(1);

    // 첫 막대 손잡이를 40만큼 왼쪽으로 끈다 → 바깥 값이 커진다.
    const float handle = before - 1.0f;
    first.Pointer(PointerEventType::Move, handle);
    CHECK(hoverReports == 1 && sharedHover && sharedHover.Value() == 0);
    first.Pointer(PointerEventType::Down, handle);
    first.Pointer(PointerEventType::Move, handle - 40);
    first.Pointer(PointerEventType::Up, handle - 40);
    CHECK(shared > 0.5f);
    REQUIRE(first.Layout(200));
    REQUIRE(second.Layout(200));
    CHECK(SplitterNear(first.splitter->SlotOffset(1), second.splitter->SlotOffset(1)));
    CHECK(second.splitter->SlotOffset(1) < before);

    // 올림 강조는 바깥 값을 따르므로 둘째 막대도 같은 손잡이를 올린 것으로 그린다(판정 자체는 첫
    // 막대).
    CHECK(!second.splitter->HoveredHandle());
    CHECK(SplitterNear(second.splitter->SlotValue(0) + second.splitter->SlotValue(1), 1.0f));
    CHECK(second.splitter->SetSlotValueSource(5, {}).Error() == ErrorCode::InvalidArgument);
}

} // namespace rocks::ui
