#include "TrackLaneTestBench.h"

#include "../Private/Time/TrackSnap.h"

#include <UiCore/VectorImageResolver.h>
#include <UiFramework/Text/TextLabel.h>

// 소스가 정하는 트랙 화면의 규칙이다(Docs/Design/UiToolkit 53.12.8절 UH7f4).

namespace rocks::ui {

namespace track_lane_rule_tests {

using namespace track_lane_test_support;

constexpr TrackItemPart Body = TrackItemPart::Body;

bool IsHit(const TrackHit& hit, uint64 id, TrackItemPart part = Body) noexcept {
    return hit == TrackHit{TrackItemId{id}, part};
}

// 어느 그림이든 자리를 주어 아이콘을 그리게 한다.
class TrackIconProbe final : public VectorImageResolver {
public:
    Result<ResolvedVectorImage> Resolve(VectorImageKey, uint32, uint32) noexcept override {
        ResolvedVectorImage image;
        image.resource = SlotHandle{1, 1};
        return Result<ResolvedVectorImage>::Success(image);
    }

    uint64 Revision() const noexcept override {
        return 0;
    }
};

const TextLabel* FindTrackTipLabel(Element* at) noexcept {
    while (at != nullptr && ElementCast<TextLabel>(at) == nullptr) {
        at = at->ChildCount() > 0 ? at->ChildAt(0) : nullptr;
    }

    return ElementCast<TextLabel>(at);
}

// 이름 상자가 left부터 right까지인지다.
bool IsNamed(const TrackBench& bench, uint64 id, double left, double right) noexcept {
    const Optional<Box2<float>> box = bench.view->NameBox(TrackItemId{id});
    return box && Near(box->min.x, left, 1e-3) && Near(box->max.x, right, 1e-3);
}

// 행 0에 표시 1(1초 "Intro")·2(9.5초 "Outro")·3(5초, 아주 긴 이름)이 있다. 글자는 4 px이다.
bool MakeMarkers(TrackBench& bench) noexcept {
    bench.tracks.styles[0].hasMarkers = true;
    const auto add = [&](uint64 id, double time, StringView name) noexcept {
        return bench.tracks.Add(
            {TrackItemId{id}, 0, TrackItemKind::Marker, time, time, false, name});
    };
    return add(3, 5, "A marker with a name that is much longer than the widest shown") &&
           add(1, 1, "Intro") && add(2, 9.5, "Outro") && bench.MakeView();
}

TEST(ToolElements_TrackLaneMarkerBox) {
    TrackBench bench;
    REQUIRE(MakeMarkers(bench));
    CHECK(IsNamed(bench, 1, 40, 70));
    // 오른쪽 끝에서 잘리면 선의 왼쪽이다.
    CHECK(IsNamed(bench, 2, 350, 380) && IsHit(bench.Hit(360, 10), 2));
    // 이름은 200 px에서 자르고, 왼쪽에서도 잘리면 오른쪽에 둔다.
    CHECK(IsNamed(bench, 3, 200, 410));
    // 상자만 잡는다. 세로선과 상자 밖은 빈 곳이다.
    CHECK(IsHit(bench.Hit(45, 10), 1) && IsHit(bench.Hit(41, 30), 0) &&
          IsHit(bench.Hit(75, 10), 0));

    // 다른 표시와 같은 시간에 놓아도 지우지 않는다.
    REQUIRE(bench.Drag({45, 10}, {205, 10}));
    CHECK(Near(bench.Start(1), 5) && Near(bench.End(1), 5) && bench.tracks.Find(3) != nullptr);
    CHECK(bench.log.kept == 1);
    // 상자로 고를 때는 닿기만 하면 된다.
    REQUIRE(bench.Drag({360, 30}, {390, 5}));
    CHECK(bench.Selected(2) && bench.Selected(3) && bench.view->SelectedCount() == 2);

    // 왼쪽 밖의 표시도 이름은 걸친다.
    REQUIRE(bench.scale->SetRange({9.6, 19.6}) && bench.Paint());
    CHECK(IsNamed(bench, 2, -4, 26) && IsHit(bench.Hit(10, 10), 2));
}

TEST(ToolElements_TrackLaneMarkerLine) {
    TrackBench bench;
    REQUIRE(MakeMarkers(bench));
    CHECK(bench.Paints({40, 0}, {1, 60}) && bench.Paints({380, 0}, {1, 60}));
    // 줄이 위로 넘어가도 선은 남고, 마지막 줄의 아래에서 끝난다.
    bench.view->SetScrollOffset(20);
    REQUIRE(bench.Paint());
    CHECK(bench.view->VisibleLaneCount() == 3 && bench.Paints({40, 0}, {1, 60}));
    bench.tracks.laneCount = 2;
    ++bench.tracks.revision;
    REQUIRE(bench.Paint());
    CHECK(bench.view->ScrollOffset() == 0 && bench.Paints({40, 0}, {1, 40}));
    // 표시 줄이라고 하지 않으면 선이 없다.
    bench.tracks.styles[0].hasMarkers = false;
    ++bench.tracks.revision;
    REQUIRE(bench.Paint());
    CHECK(!bench.Paints({40, 0}, {1, 40}) && IsNamed(bench, 1, 40, 70));
}

// 줄 0은 번호를 모으는 줄이다. 글자는 4 px, 1초는 40 px이다.
TEST(ToolElements_TrackLaneJoinsMarkers) {
    TrackBench bench;
    // 눈금은 화면의 아래(60 px)까지, 표시의 세로선은 마지막 줄의 아래(40 px)까지다.
    bench.tracks.laneCount = 2;
    bench.tracks.styles[0].hasMarkers = true;
    bench.tracks.styles[0].joinsMarkers = true;
    const auto add = [&](uint64 id, double time, StringView name, StringView tip) noexcept {
        FakeItem item{TrackItemId{id}, 0, TrackItemKind::Marker, time, time, false, name};
        item.toolTip = tip;
        return bench.tracks.Add(item);
    };
    // 상자는 이름 하나면 14 px이고, 셋째는 앞의 둘이 "1–2"(22 px)로 넓어져 닿는다.
    REQUIRE(add(3, 1.5, "3", "Third") && add(1, 1.0, "1", "First") && add(2, 1.3, "2", "Second") &&
            add(4, 5.0, "4", "") && bench.MakeView());
    CHECK(IsNamed(bench, 1, 40, 62) && !bench.view->NameBox(TrackItemId{2}) &&
          !bench.view->NameBox(TrackItemId{3}) && IsNamed(bench, 4, 200, 214));
    // 세로선이 없다.
    CHECK(!bench.Paints({40, 0}, {1, 40}) && !bench.Paints({200, 0}, {1, 40}));

    // 모은 것의 툴팁은 시간 순서로 잇는다. 하나면 이름과 시간이다.
    REQUIRE(bench.Send(PointerEventType::Move, {50, 10}));
    auto tip = bench.view->MakeToolTip();
    const TextLabel* const label = tip ? FindTrackTipLabel(tip.Value().Get()) : nullptr;
    CHECK(label != nullptr && label->GetText() == "First\nSecond\nThird");

    // 고르거나 끌 수 없다. 누르면 빈 곳이다.
    CHECK(IsHit(bench.Hit(50, 10), 1));
    int32 empty = 0;
    bench.view->SetOnClick(TrackLaneView::ClickHandler::CreateLambda(
        [&](const PointerEvent&, double, const TrackHit& hit) noexcept {
            empty += hit.id == TrackItemId::None ? 1 : 0;
        }));
    REQUIRE(bench.Click({50, 10}));
    CHECK(empty == 1 && bench.view->SelectedCount() == 0);
    REQUIRE(bench.Drag({30, 18}, {230, 2}));
    REQUIRE(bench.view->SelectAll());
    CHECK(bench.view->SelectedCount() == 0 && bench.Start(1) == 1.0 && bench.log.begun == 0);

    // 옆으로 넘겨 앞의 표시가 화면 밖에 있어도 같은 것끼리 모인다.
    REQUIRE(bench.scale->SetRange({1.4, 11.4}) && bench.Paint());
    CHECK(IsNamed(bench, 1, -16, 6) && !bench.view->NameBox(TrackItemId{3}));
    // 확대하면 갈라진다.
    REQUIRE(bench.scale->SetRange({1, 3}) && bench.Paint());
    CHECK(IsNamed(bench, 1, 0, 14) && IsNamed(bench, 2, 60, 74) && IsNamed(bench, 3, 100, 114));
}

TEST(ToolElements_TrackLaneJoinsManyMarkers) {
    TrackBench bench;
    bench.tracks.styles[0].hasMarkers = true;
    bench.tracks.styles[0].joinsMarkers = true;
    // 같은 자리의 열둘이다. 툴팁은 열 줄과 나머지의 수다.
    constexpr uint64 Count = 12;
    for (uint64 id = 1; id <= Count; ++id) {
        REQUIRE(bench.tracks.Add({TrackItemId{id}, 0, TrackItemKind::Marker, 9.0, 9.0, false,
                                  id == Count ? StringView("9") : StringView("1")}));
    }

    // 오른쪽 끝에 걸쳐 왼쪽으로 넘어가면 앞의 것을 덮으므로 함께 모은다.
    REQUIRE(bench.tracks.Add({TrackItemId{20}, 0, TrackItemKind::Marker, 9.8, 9.8, false, "Z"}));
    REQUIRE(bench.MakeView());
    CHECK(IsNamed(bench, 1, 360, 382) && !bench.view->NameBox(TrackItemId{20}));
    REQUIRE(bench.Send(PointerEventType::Move, {370, 10}));
    auto tip = bench.view->MakeToolTip();
    const TextLabel* const label = tip ? FindTrackTipLabel(tip.Value().Get()) : nullptr;
    CHECK(label != nullptr && label->GetText() == "1\n1\n1\n1\n1\n1\n1\n1\n1\n1\n3 more");
}

// 색이 같으면 그 색이고 섞이면 회색이다. 오른쪽 누르기와 두 번 누르기도 빈 곳으로 간다.
TEST(ToolElements_TrackLaneJoinedMarkerColorAndClicks) {
    TrackBench bench;
    bench.tracks.styles[0].hasMarkers = true;
    bench.tracks.styles[0].joinsMarkers = true;
    const auto add = [&](uint64 id, double time, StringView name, ThemeSlot color) noexcept {
        FakeItem item{TrackItemId{id}, 0, TrackItemKind::Marker, time, time, false, name};
        item.color = ColorRef::FromTheme(color);
        return bench.tracks.Add(item);
    };
    REQUIRE(add(1, 1.0, "1", ThemeSlot::AccentBlue) && add(2, 1.1, "2", ThemeSlot::AccentBlue) &&
            add(3, 5.0, "3", ThemeSlot::AccentBlue) && add(4, 5.1, "4", ThemeSlot::AccentPink) &&
            bench.MakeView());
    // left에서 시작하는 상자 가운데 color의 RGB로 그린 것이 있는지다.
    const auto isPainted = [&](float left, ThemeSlot color) noexcept {
        PaintList list(bench.allocator);
        CHECK(bench.view->OnPaint(list, 0));
        const LinearColor expected = list.Theme().Get(color);
        for (const PaintBox& box : list.Boxes()) {
            if (Near(box.geometry.render.Apply({0, 0}).x, left) && Near(box.color.r, expected.r) &&
                Near(box.color.g, expected.g) && Near(box.color.b, expected.b)) {
                return true;
            }
        }

        return false;
    };
    CHECK(isPainted(40, ThemeSlot::AccentBlue) && !isPainted(40, ThemeSlot::AccentGray));
    CHECK(isPainted(200, ThemeSlot::AccentGray) && !isPainted(200, ThemeSlot::AccentBlue));

    int32 empty = 0;
    const auto count = [&](const PointerEvent&, double, const TrackHit& hit) noexcept {
        empty += hit.id == TrackItemId::None ? 1 : 0;
    };
    bench.view->SetOnRightClick(TrackLaneView::ClickHandler::CreateLambda(count));
    bench.view->SetOnDoubleClick(TrackLaneView::ClickHandler::CreateLambda(count));
    REQUIRE(bench.Click({50, 10}, input::MouseButton::Right));
    CHECK(empty == 1 && bench.view->SelectedCount() == 0);
    PointerEvent twice{PointerEventType::Down, {50, 10}};
    twice.clickCount = 2;
    REQUIRE(bench.app.RoutePointer(twice));
    CHECK(empty == 2 && bench.view->SelectedCount() == 0);
}

TEST(ToolElements_TrackLaneKeyNames) {
    TrackBench bench;
    bench.tracks.styles[1].keyNames = true;
    const auto key = [&](uint64 id, double time, StringView name, bool icon) noexcept {
        return bench.tracks.Add(
            {TrackItemId{id}, 1, TrackItemKind::Key, time, time, false, name, 0, icon});
    };
    REQUIRE(key(12, 3, "Trail", true) && key(10, 1, "Hit", false) &&
            key(11, 2, "Footstep Left", false) && key(20, 6, "First", false) &&
            key(21, 6, "Second", false) && bench.MakeView());
    CHECK(IsNamed(bench, 10, 48.5, 60.5));
    // 다음 키에 닿으면 자른다. 읽은 차례는 시간의 차례가 아니다.
    CHECK(IsNamed(bench, 11, 88.5, 111.5) && IsHit(bench.Hit(100, 30), 11));
    // 아이콘 12 px, 사이 4 px, 이름 20 px이다.
    CHECK(IsNamed(bench, 12, 128.5, 164.5) && IsHit(bench.Hit(130, 30), 12, TrackItemPart::Icon) &&
          IsHit(bench.Hit(150, 30), 12));
    // 같은 시간이면 맨 위의 것만 보인다.
    CHECK(!bench.view->NameBox(TrackItemId{20}) && bench.view->NameBox(TrackItemId{21}) &&
          IsHit(bench.Hit(240, 30), 21));
    // 아이콘을 끌면 몸을 끈 것과 같다.
    REQUIRE(bench.Drag({130, 30}, {170, 30}));
    CHECK(Near(bench.Start(12), 4) && bench.log.kept == 1);

    // 화면 왼쪽 밖에서 시작했거나 끝난 막대는 키의 이름을 막지 않고, 상자로도 골라지지 않는다.
    REQUIRE(bench.tracks.Bar(30, 1, 0.2, 9) && bench.tracks.Bar(31, 1, 0.3, 0.6) &&
            bench.scale->SetRange({1.5, 11.5}) && bench.Paint());
    CHECK(IsNamed(bench, 10, -11.5, 0.5));
    REQUIRE(bench.Drag({395, 38}, {-40, 22}));
    CHECK(bench.Selected(30) && bench.Selected(11) && !bench.Selected(31));

    bench.tracks.styles[1].keyNames = false;
    REQUIRE(bench.scale->SetRange({0, 10}));
    bench.tracks.items.Clear();
    REQUIRE(key(10, 1, "Hit", false));
    ++bench.tracks.revision;
    REQUIRE(bench.Paint());
    CHECK(!bench.view->NameBox(TrackItemId{10}) && IsHit(bench.Hit(55, 30), 0));
}

TEST(ToolElements_TrackLaneLongBarName) {
    TrackBench bench;
    // 63자 × 4 px = 252 px이다. 막대의 이름은 막대의 끝(6 px 앞)에서만 자른다.
    constexpr StringView Name = "A clip with a name that is much longer than two hundred pixels.";
    REQUIRE(bench.tracks.Add({TrackItemId{1}, 0, TrackItemKind::Bar, 0, 9, false, Name}) &&
            bench.tracks.Add({TrackItemId{2}, 1, TrackItemKind::Bar, 0, 4, false, Name}) &&
            bench.MakeView());
    CHECK(IsNamed(bench, 1, 6, 258) && IsNamed(bench, 2, 6, 154));
}

TEST(ToolElements_TrackLaneTiersAndIcons) {
    TrackBench bench;
    bench.tracks.styles[0].tiers = 2;
    bench.tracks.laneHeight = 40;
    const auto bar = [&](uint64 id, double start, double end, uint8 tier) noexcept {
        return bench.tracks.Add(
            {TrackItemId{id}, 0, TrackItemKind::Bar, start, end, false, "Walk", tier, true});
    };
    // 단이 넘으면 마지막 단이다.
    REQUIRE(bar(1, 1, 4, 0) && bar(2, 4, 6, 1) && bar(3, 6, 6.4, 9) && bench.MakeView());
    CHECK(IsHit(bench.Hit(100, 10), 1) && IsHit(bench.Hit(100, 30), 0));
    CHECK(IsHit(bench.Hit(200, 30), 2) && IsHit(bench.Hit(200, 10), 0) &&
          IsHit(bench.Hit(250, 30), 3));
    CHECK(IsHit(bench.Hit(50, 10), 1, TrackItemPart::Icon) && bench.view->NameBox(TrackItemId{1}));
    // 폭 16 px인 막대에는 아이콘도 이름도 들어가지 않는다.
    CHECK(!bench.view->NameBox(TrackItemId{3}));
    CHECK(bench.view->QueryMouseCursor({50, 10}) != input::MouseCursor::ResizeHorizontal);
    // 끝에서는 아이콘이 있어도 자른다.
    CHECK(IsHit(bench.Hit(41, 10), 1, TrackItemPart::Start));
    // 막대가 아이콘보다 낮으면 이름만 둔다.
    bench.tracks.laneHeight = 20;
    ++bench.tracks.revision;
    REQUIRE(bench.Paint());
    CHECK(IsHit(bench.Hit(50, 5), 1) && bench.view->NameBox(TrackItemId{1}));
}

TEST(ToolElements_TrackLaneItemToolTip) {
    TrackBench bench;
    const auto bar = [&](uint64 id, usize lane, StringView toolTip) noexcept {
        return bench.tracks.Add(
            {TrackItemId{id}, lane, TrackItemKind::Bar, 1, 4, false, "Walk", 0, true, toolTip});
    };
    REQUIRE(bar(1, 0, "Walk is broken") && bar(2, 1, "") && bench.MakeView());
    const auto tipAt = [&](Vec2 at, StringView expected) noexcept {
        if (!bench.Send(PointerEventType::Move, at)) {
            return false;
        }

        auto tip = bench.view->MakeToolTip();
        const TextLabel* label = tip ? FindTrackTipLabel(tip.Value().Get()) : nullptr;
        return label != nullptr && label->GetText() == expected;
    };
    // 아이콘에 따로 적은 것이 없으면 아이콘 위에서도 항목의 것이다.
    CHECK(tipAt({120, 10}, "Walk is broken") && tipAt({50, 10}, "Walk is broken"));
    CHECK(!tipAt({120, 30}, "Walk is broken"));
}

TEST(ToolElements_TrackLaneIconColor) {
    TrackBench bench;
    REQUIRE(
        bench.tracks.Add({TrackItemId{1}, 0, TrackItemKind::Bar, 1, 4, false, "Walk", 0, true}) &&
        bench.MakeView());
    TrackIconProbe icons;
    PaintList list(bench.allocator);
    list.SetVectorImageResolver(&icons);
    REQUIRE(bench.view->OnPaint(list, 0));
    bool isFound = false;
    for (const PaintBox& box : list.Boxes()) {
        isFound = isFound || (box.color == IconColor && Near(box.geometry.size.x, 12));
    }

    CHECK(isFound);
}

TEST(ToolElements_TrackLaneMovesBetweenLanes) {
    TrackBench bench;
    bench.tracks.movableLanes = 2;
    REQUIRE(bench.MakeWithoutFrames());
    // 허락하지 않은 줄과 화면 밖에서는 갈 수 있는 데까지다.
    REQUIRE(bench.Drag({80, 30}, {80, 50}));
    CHECK(bench.Lane(11) == 1 && bench.log.kept == 0 && bench.log.dropped == 1);
    REQUIRE(bench.Drag({80, 30}, {80, -40}));
    CHECK(bench.Lane(11) == 0 && Near(bench.Start(11), 2) && bench.log.kept == 1);
    REQUIRE(bench.Drag({80, 10}, {80, 55}));
    CHECK(bench.Lane(11) == 1 && bench.log.kept == 2);

    // 취소하면 줄도 돌아온다.
    REQUIRE(bench.Send(PointerEventType::Down, {80, 30}));
    REQUIRE(bench.Send(PointerEventType::Move, {100, 10}));
    CHECK(bench.Lane(11) == 0 && Near(bench.Start(11), 2.5));
    REQUIRE(bench.Tap(input::Key::Escape));
    CHECK(bench.Lane(11) == 1 && Near(bench.Start(11), 2) && bench.log.kept == 2);
    REQUIRE(bench.Send(PointerEventType::Up, {100, 10}));

    // 끄는 동안 하나가 사라져도 나머지는 가던 줄에 놓인다. 같은 줄이면 다시 묻지 않는다.
    REQUIRE(bench.tracks.Key(40, 1, 8) && bench.Paint());
    REQUIRE(bench.view->Select(TrackItemId{11}, SelectMode::Replace));
    REQUIRE(bench.view->Select(TrackItemId{40}, SelectMode::Add));
    REQUIRE(bench.Send(PointerEventType::Down, {80, 30}));
    REQUIRE(bench.Send(PointerEventType::Move, {80, 10}));
    const int32 asks = bench.tracks.laneAsks;
    REQUIRE(bench.Send(PointerEventType::Move, {84, 12}));
    CHECK(bench.Lane(11) == 0 && bench.Lane(40) == 0 && bench.tracks.laneAsks == asks);
    const TrackItemId gone{40};
    REQUIRE(bench.tracks.RemoveItems({&gone, 1}));
    REQUIRE(bench.Send(PointerEventType::Up, {80, 10}));
    CHECK(bench.Lane(11) == 0 && Near(bench.Start(11), 2) && bench.log.kept == 3);
    REQUIRE(bench.Drag({80, 10}, {80, 30}));
    CHECK(bench.Lane(11) == 1 && bench.log.kept == 4);

    // 하나라도 갈 수 없으면 모두 제 줄에 남는다.
    REQUIRE(bench.view->Select(TrackItemId{2}, SelectMode::Replace));
    REQUIRE(bench.view->Select(TrackItemId{12}, SelectMode::Add));
    REQUIRE(bench.Drag({120, 30}, {140, 10}));
    CHECK(bench.Lane(2) == 0 && bench.Lane(12) == 1 && Near(bench.Start(12), 3.5) &&
          Near(bench.Start(2), 5.5));
    // 자를 때는 줄을 바꾸지 않는다.
    REQUIRE(bench.view->Select(TrackItemId{2}, SelectMode::Replace));
    REQUIRE(bench.Drag({259, 10}, {279, 30}));
    CHECK(bench.Lane(2) == 0 && Near(bench.End(2), 7));

    // 새 줄의 같은 시간에 있던 키는 지운다.
    REQUIRE(bench.tracks.Key(30, 0, 1) && bench.Paint());
    REQUIRE(bench.Drag({40, 30}, {40, 10}));
    CHECK(bench.Lane(10) == 0 && bench.tracks.Find(30) == nullptr);
}

TEST(ToolElements_TrackLaneKeepsOverlappedKeys) {
    TrackBench bench;
    bench.tracks.styles[1].keepOverlappedKeys = true;
    REQUIRE(bench.Make());
    REQUIRE(bench.Drag({40, 30}, {80, 30}));
    CHECK(Near(bench.Start(10), 2) && bench.tracks.Find(11) != nullptr && bench.log.kept == 1);
}

TEST(ToolElements_TrackLaneSnaps) {
    TrackBench bench;
    bench.tracks.snaps = true;
    REQUIRE(bench.MakeWithoutFrames());
    // 막대 2의 처음이 막대 1의 끝에서 3 px이다. 함께 고른 키도 똑같이 1초 간다.
    REQUIRE(bench.view->Select(TrackItemId{2}, SelectMode::Replace));
    REQUIRE(bench.view->Select(TrackItemId{12}, SelectMode::Add));
    REQUIRE(bench.Send(PointerEventType::Down, {220, 10}));
    REQUIRE(bench.Send(PointerEventType::Move, {183, 10}));
    CHECK(bench.view->SnapLine() && Near(*bench.view->SnapLine(), 4));
    CHECK(Near(bench.Start(2), 4) && Near(bench.End(2), 5) && Near(bench.Start(12), 2));
    CHECK(bench.Paints({160, 0}, {1, 60}));
    // 6 px 떨어지면 붙지 않는다.
    REQUIRE(bench.Send(PointerEventType::Move, {186, 10}));
    CHECK(!bench.view->SnapLine() && Near(bench.Start(2), 4.15) && Near(bench.Start(12), 2.15));
    // 옮기는 것들의 처음 자리에는 붙지 않는다.
    REQUIRE(bench.Send(PointerEventType::Move, {222, 10}));
    CHECK(!bench.view->SnapLine() && Near(bench.Start(2), 5.05));
    REQUIRE(bench.Send(PointerEventType::Move, {183, 10}));
    REQUIRE(bench.Tap(input::Key::Escape));
    CHECK(!bench.view->SnapLine() && Near(bench.Start(2), 5) && Near(bench.Start(12), 3));
    // 소스는 함께 고른 것이 아니라 누른 것을 받는다.
    CHECK(bench.tracks.snapPressed == TrackItemId{2});
    REQUIRE(bench.Send(PointerEventType::Up, {183, 10}));

    // 끝을 자를 때는 그 끝만 붙는다.
    REQUIRE(bench.view->Select(TrackItemId{1}, SelectMode::Replace));
    REQUIRE(bench.Drag({159, 10}, {197, 10}));
    CHECK(Near(bench.Start(1), 1) && Near(bench.End(1), 5) && !bench.view->SnapLine());
}

TEST(ToolElements_TrackLaneSnapsTheEnd) {
    TrackBench bench;
    bench.tracks.snaps = true;
    // 빼고 더하면 마지막 자리가 어긋나는 시간이다.
    constexpr double Candidate = 221.0 / 30.0;
    REQUIRE(bench.tracks.Bar(1, 0, 1.1, 3.4) && bench.tracks.Bar(2, 1, Candidate, 9) &&
            bench.MakeView());
    bench.scale->SetWholeFrames(false);
    // 막대 1의 앞 끝 가까이에는 후보가 없다. 뒤 끝이 후보에서 3 px 앞이다.
    REQUIRE(bench.Send(PointerEventType::Down, {90, 10}));
    REQUIRE(bench.Send(PointerEventType::Move, {245.6667f, 10}));
    CHECK(bench.view->SnapLine() && *bench.view->SnapLine() == Candidate);
    CHECK(bench.End(1) == Candidate && Near(bench.Start(1), Candidate - 2.3));
    // 후보까지 가지 못하면 선이 없다.
    bench.tracks.latest = 7;
    REQUIRE(bench.Send(PointerEventType::Move, {246, 10}));
    CHECK(!bench.view->SnapLine() && Near(bench.End(1), 7));
    bench.tracks.latest = 1000;
    REQUIRE(bench.Send(PointerEventType::Move, {246, 10}));
    CHECK(bench.view->SnapLine());
    // 옮기지 못했으면 선도 없다.
    bench.tracks.failMoves = true;
    REQUIRE(bench.Send(PointerEventType::Move, {247, 10}));
    CHECK(!bench.view->SnapLine());
    bench.tracks.failMoves = false;
    REQUIRE(bench.Send(PointerEventType::Up, {246, 10}));
    CHECK(bench.End(1) == Candidate && bench.log.kept == 1);
}

TEST(ToolElements_TrackLaneSourceClampsTime) {
    TrackBench bench;
    bench.tracks.earliest = 0;
    bench.tracks.latest = 4;
    REQUIRE(bench.Make());
    // 끝까지 늘어난 막대를 더 끌어도 바뀐 것이 없다.
    REQUIRE(bench.Drag({159, 10}, {190, 10}));
    CHECK(bench.End(1) == 4 && bench.log.kept == 0 && bench.log.dropped == 1);
    // 겹친 키는 잘린 자리에서 찾는다.
    REQUIRE(bench.tracks.Key(30, 1, 0) && bench.Paint());
    REQUIRE(bench.Drag({80, 30}, {-40, 30}));
    CHECK(bench.Start(11) == 0 && bench.tracks.Find(30) == nullptr && bench.log.kept == 1);
}

TEST(ToolElements_TrackLaneSnapNearest) {
    SystemAllocator allocator;
    TimeScale scale(allocator);
    REQUIRE(scale.SetFormat({TimeDisplay::Frames, FrameRate::TryCreate(10, 1).Value()}));
    const TrackSnapTime times[] = {{4.06}, {platform::PlatformMath::QuietNaN<double>()}, {5.95}};
    const TrackItemPlace bar{TrackItemId{1}, 5, 6};
    constexpr double Reach = 0.125;
    const auto find = [&](TrackItemPart part, double seconds) noexcept {
        return FindTrackSnap(times, bar, part, seconds, Reach, scale);
    };
    // 프레임(4.1)이 더 가까우면 붙지 않고, 후보가 더 가까우면 붙는다.
    CHECK(!find(Body, -0.91));
    const Optional<TrackSnap> near = find(Body, -0.925);
    CHECK(near && Near(near->time, 4.06) && Near(near->seconds, -0.94));
    scale.SetWholeFrames(false);
    CHECK(find(Body, -0.91));
    // 두 끝 가운데 가까운 쪽이다.
    const Optional<TrackSnap> end = find(Body, -0.04);
    CHECK(end && Near(end->time, 5.95) && Near(end->seconds, -0.05));
    // 붙으면 한 프레임보다 짧아지는 자리다.
    CHECK(!find(TrackItemPart::Start, 0.94) && find(TrackItemPart::End, -0.04));
    // 정확히 Reach만큼 떨어지면 붙지 않는다. 모두 이진수로 정확한 값이다.
    const TrackSnapTime four[] = {{4}};
    CHECK(!FindTrackSnap(four, bar, Body, -0.875, Reach, scale));
    CHECK(FindTrackSnap(four, bar, Body, -0.890625, Reach, scale));
}

TEST(ToolElements_TrackLaneChoosesWhatMoves) {
    TrackBench bench;
    bench.tracks.movesSameKind = true;
    REQUIRE(bench.MakeWithoutFrames());
    REQUIRE(bench.view->Select(TrackItemId{1}, SelectMode::Replace));
    REQUIRE(bench.view->Select(TrackItemId{11}, SelectMode::Add));
    REQUIRE(bench.Drag({100, 10}, {120, 10}));
    CHECK(Near(bench.Start(1), 1.5) && Near(bench.Start(11), 2) &&
          bench.view->SelectedCount() == 2);
    REQUIRE(bench.Drag({80, 30}, {90, 30}));
    CHECK(Near(bench.Start(1), 1.5) && Near(bench.Start(11), 2.25));
    // 키보드에는 누른 항목이 없다.
    REQUIRE(bench.view->NudgeSelected(1));
    CHECK(Near(bench.Start(1), 1.6) && Near(bench.Start(11), 2.35) && bench.log.kept == 3);

    // 옮길 수 없는 것을 누르면 나머지도 움직이지 않는다. 자르는 손잡이도 없다.
    bench.tracks.pinned = TrackItemId{1};
    REQUIRE(bench.Send(PointerEventType::Down, {100, 10}));
    REQUIRE(bench.Send(PointerEventType::Move, {140, 10}));
    CHECK(!bench.view->IsDragging());
    // 놓을 때까지 다시 묻지 않는다.
    bench.tracks.pinned = TrackItemId::None;
    REQUIRE(bench.Send(PointerEventType::Move, {150, 10}));
    CHECK(!bench.view->IsDragging());
    bench.tracks.pinned = TrackItemId{1};
    REQUIRE(bench.Send(PointerEventType::Up, {140, 10}));
    CHECK(Near(bench.Start(1), 1.6) && Near(bench.Start(11), 2.35) && bench.log.begun == 3);
    CHECK(IsHit(bench.Hit(65, 10), 1) && IsHit(bench.Hit(201, 10), 2, TrackItemPart::Start));
}

TEST(ToolElements_TrackLaneKeepsRequired) {
    TrackBench bench;
    bench.tracks.required = TrackItemId{1};
    REQUIRE(bench.Make() && bench.view->SelectAll() && bench.view->DeleteSelected());
    // 남겨야 할 막대와 읽기 전용 막대다.
    CHECK(bench.tracks.items.Size() == 2 && bench.tracks.Find(1) != nullptr &&
          bench.tracks.Find(3) != nullptr && bench.log.kept == 1);
    // 그것뿐이면 묶음을 열지 않는다.
    CHECK(bench.view->DeleteSelected() && bench.log.begun == 1);
}

TEST(ToolElements_TrackLaneDoubleClick) {
    TrackBench bench;
    REQUIRE(bench.Make());
    const auto press = [&](Vec2 at) noexcept {
        PointerEvent event{PointerEventType::Down, at};
        event.clickCount = 2;
        return static_cast<bool>(bench.app.RoutePointer(event)) &&
               bench.Send(PointerEventType::Move, at + Vec2{40, 0}) &&
               bench.Send(PointerEventType::Up, at + Vec2{40, 0});
    };
    // 듣는 쪽이 없으면 보통 누름이다.
    REQUIRE(press({100, 10}));
    CHECK(Near(bench.Start(1), 2));

    int32 calls = 0;
    double time = -1;
    TrackHit clicked;
    bench.view->SetOnDoubleClick(TrackLaneView::ClickHandler::CreateLambda(
        [&](const PointerEvent&, double at, const TrackHit& hit) noexcept {
            ++calls;
            time = at;
            clicked = hit;
        }));
    REQUIRE(bench.view->Select(TrackItemId{11}, SelectMode::Add) && press({100, 10}));
    CHECK(calls == 1 && Near(time, 2.5) && IsHit(clicked, 1) && Near(bench.Start(1), 2));
    CHECK(bench.Selected(1) && bench.view->SelectedCount() == 1 && !bench.view->IsDragging());
    REQUIRE(press({300, 30}));
    CHECK(calls == 2 && IsHit(clicked, 0) && bench.view->SelectedCount() == 0);
    // 수정 키를 누르면 고르기다.
    REQUIRE(bench.Key(input::Key::LeftShift) && press({80, 30}) &&
            bench.Key(input::Key::LeftShift, false));
    CHECK(calls == 2);
}

TEST(ToolElements_TrackLaneClick) {
    TrackBench bench;
    REQUIRE(bench.Make());
    int32 calls = 0;
    double time = -1;
    TrackHit clicked;
    const auto listen = [&]() noexcept {
        bench.view->SetOnClick(TrackLaneView::ClickHandler::CreateLambda(
            [&](const PointerEvent&, double at, const TrackHit& hit) noexcept {
                ++calls;
                time = at;
                clicked = hit;
            }));
    };
    listen();
    // 누를 때가 아니라 뗄 때 알린다.
    REQUIRE(bench.Send(PointerEventType::Down, {100, 10}));
    CHECK(calls == 0 && bench.Selected(1));
    REQUIRE(bench.Send(PointerEventType::Up, {100, 10}));
    CHECK(calls == 1 && Near(time, 2.5) && IsHit(clicked, 1));
    // 이미 고른 것을 다시 눌러도, 읽기 전용 항목도, 빈 곳도 알린다.
    REQUIRE(bench.Click({100, 10}));
    CHECK(calls == 2);
    REQUIRE(bench.Click({60, 50}));
    CHECK(calls == 3 && IsHit(clicked, 3));
    REQUIRE(bench.Click({300, 30}));
    CHECK(calls == 4 && IsHit(clicked, 0) && Near(time, 7.5));

    // 끌기, 끌 수 없는 항목을 끌려 한 것, 취소, 오른쪽, 수정 키는 누름이 아니다.
    REQUIRE(bench.Drag({100, 10}, {140, 10}) && bench.Drag({60, 50}, {100, 50}) &&
            bench.Drag({300, 25}, {340, 35}));
    REQUIRE(bench.Click({140, 10}, input::MouseButton::Right));
    REQUIRE(bench.Send(PointerEventType::Down, {140, 10}) && bench.Tap(input::Key::Escape) &&
            bench.Send(PointerEventType::Up, {140, 10}));
    REQUIRE(bench.Key(input::Key::LeftShift) && bench.Click({140, 10}) && bench.Click({300, 30}) &&
            bench.Key(input::Key::LeftShift, false));
    CHECK(calls == 4);

    // 처리기는 실행되는 동안에 뗄 수 있다.
    bench.view->SetOnClick(TrackLaneView::ClickHandler::CreateLambda(
        [&](const PointerEvent&, double, const TrackHit&) noexcept {
            ++calls;
            bench.view->SetOnClick({});
        }));
    REQUIRE(bench.Click({140, 10}) && bench.Click({140, 10}));
    CHECK(calls == 5);
}

TEST(ToolElements_TrackLaneTellsTheDraggedTime) {
    TrackBench bench;
    REQUIRE(bench.Make());
    int32 calls = 0;
    double time = -1;
    TrackHit dragged;
    bench.view->SetOnDragged(TrackLaneView::DragHandler::CreateLambda(
        [&](const PointerEvent&, double at, const TrackHit& hit) noexcept {
            ++calls;
            time = at;
            dragged = hit;
        }));
    REQUIRE(bench.Send(PointerEventType::Down, {100, 10}));
    CHECK(calls == 0);
    REQUIRE(bench.Send(PointerEventType::Move, {121, 10}));
    CHECK(calls == 1 && Near(time, 1.5) && IsHit(dragged, 1));
    REQUIRE(bench.Tap(input::Key::Escape));
    CHECK(calls == 1);
    REQUIRE(bench.Send(PointerEventType::Up, {121, 10}));
    REQUIRE(bench.Drag({159, 10}, {179, 10}));
    CHECK(calls == 3 && Near(time, 4.5) && IsHit(dragged, 1, TrackItemPart::End));

    // 듣는 쪽이 소스를 떼면 끌기는 취소된다.
    bench.view->SetOnDragged(TrackLaneView::DragHandler::CreateLambda(
        [&](const PointerEvent&, double, const TrackHit&) noexcept {
            bench.view->SetSource(nullptr);
        }));
    REQUIRE(bench.Drag({100, 10}, {140, 10}));
    CHECK(Near(bench.Start(1), 1) && !bench.log.open && bench.log.kept == 1 &&
          !bench.view->IsDragging());

    // 사라진 항목이 선택에서 빠질 때 소스를 떼도 같다.
    TrackBench other;
    REQUIRE(other.Make());
    other.view->SetOnDragged(TrackLaneView::DragHandler::CreateLambda(
        [&](const PointerEvent&, double, const TrackHit&) noexcept { ++calls; }));
    REQUIRE(other.view->Select(TrackItemId{1}, SelectMode::Replace));
    REQUIRE(other.view->Select(TrackItemId{2}, SelectMode::Add));
    REQUIRE(other.Send(PointerEventType::Down, {100, 10}));
    REQUIRE(other.Send(PointerEventType::Move, {120, 10}));
    const int32 told = calls;
    other.view->SetOnSelectionChanged(TrackLaneView::ChangedHandler::CreateLambda(
        [&]() noexcept { other.view->SetSource(nullptr); }));
    const TrackItemId gone{2};
    REQUIRE(other.tracks.RemoveItems({&gone, 1}));
    PointerEvent up{PointerEventType::Up, {140, 10}};
    up.button = input::MouseButton::Left;
    REQUIRE(other.app.RoutePointer(up));
    CHECK(calls == told && Near(other.Start(1), 1) && !other.log.open && other.log.kept == 0);
}

TEST(ToolElements_TrackLaneInsertMark) {
    TrackBench bench;
    REQUIRE(bench.Make());
    const Optional<usize> lane = bench.view->FindLane({100, 30});
    const Optional<double> time = bench.view->FindTime({100, 30});
    REQUIRE(lane && time);
    CHECK(*lane == 1 && Near(*time, 2.5));
    bench.view->SetInsertMark(*lane, *time);
    CHECK(bench.Paints({99, 20}, {2, 19}));
    bench.view->SetInsertMark(0, platform::PlatformMath::QuietNaN<double>());
    CHECK(bench.Paints({99, 20}, {2, 19}));
    bench.view->ClearInsertMark();
    CHECK(!bench.Paints({99, 20}, {2, 19}));

    // 화면 밖과 마지막 줄의 아래에는 줄이 없다.
    CHECK(!bench.view->FindLane({-1, 30}) && !bench.view->FindTime({400, 30}));
    bench.tracks.laneCount = 1;
    ++bench.tracks.revision;
    REQUIRE(bench.Paint());
    CHECK(!bench.view->FindLane({100, 30}) && bench.view->FindTime({100, 30}));
}

// 줄의 글은 항목이 없어도, 옆으로 넘겨도 왼쪽 끝에 있다. 소스가 그리는 줄에도 있다.
TEST(ToolElements_TrackLaneCaptions) {
    TrackBench bench;
    bench.drawsText = true;
    REQUIRE(bench.Make());
    const auto count = [&](float left) noexcept {
        PaintList list(bench.allocator);
        CHECK(bench.view->OnPaint(list, 0));
        usize found = 0;
        for (const PaintBox& box : list.Boxes()) {
            const Vec2 at = box.geometry.render.Apply({0, 0});
            // 항목이 없는 둘째 줄(20–40 px)의 왼쪽 끝이다.
            found += at.x < left && at.y >= 20 && at.y + box.geometry.size.y <= 40 ? 1u : 0u;
        }

        return found;
    };
    bench.tracks.items.Clear();
    ++bench.tracks.revision;
    REQUIRE(bench.Paint());
    const usize empty = count(200);
    bench.tracks.captionLane = 1;
    ++bench.tracks.revision;
    REQUIRE(bench.Paint());
    const usize shown = count(200);
    CHECK(shown > empty);
    REQUIRE(bench.scale->SetRange({5, 6}) && bench.Paint());
    CHECK(count(200) == shown);
    bench.tracks.styles[1].sourcePainted = true;
    ++bench.tracks.revision;
    REQUIRE(bench.Paint());
    CHECK(count(200) == shown);
    bench.tracks.captionLane = 0;
    ++bench.tracks.revision;
    REQUIRE(bench.Paint());
    CHECK(count(200) == empty);
}

TEST(ToolElements_TrackLaneSourcePaints) {
    TrackBench bench;
    REQUIRE(bench.Make());
    CHECK(bench.Paints({40, 2}, {120, 15}));
    bench.tracks.styles[0].sourcePainted = true;
    ++bench.tracks.revision;
    REQUIRE(bench.Paint());
    // 막대 1의 상자는 40–160 px이다.
    CHECK(!bench.Paints({40, 2}, {120, 15}));
    bench.tracks.paints = 0;
    (void)bench.Paints({0, 0}, {});
    CHECK(bench.tracks.paints == 1 && bench.tracks.paintedLane == 0 &&
          bench.tracks.paintedSize == Vec2(400, 19) &&
          bench.tracks.paintedTime == Interval<double>(0, 10));
    // 항목은 그리지 않지만 잡힌다.
    CHECK(!bench.view->NameBox(TrackItemId{1}) && IsHit(bench.Hit(100, 10), 1));
    // 읽은 뒤에 바뀐 소스에는 줄 번호를 주지 않는다.
    ++bench.tracks.revision;
    (void)bench.Paints({0, 0}, {});
    CHECK(bench.tracks.paints == 1);
}

} // namespace track_lane_rule_tests

} // namespace rocks::ui
