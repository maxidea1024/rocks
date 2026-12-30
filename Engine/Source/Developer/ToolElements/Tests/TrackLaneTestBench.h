#pragma once

#include "CurveViewTestBench.h"

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <ToolElements/Time/TimeScale.h>
#include <ToolElements/Time/TrackLaneSource.h>
#include <ToolElements/Time/TrackLaneView.h>
#include <UiCore/PaintList.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

#include <Base/InitializerList.h>

// 트랙 화면 시험이 함께 쓰는 화면과 소스다(TrackLaneViewTests·TrackLaneRuleTests).

namespace rocks::ui::track_lane_test_support {

using curve_test_support::EditLog;
using curve_test_support::Near;

// 아이콘이 있는 항목의 아이콘 색이다.
constexpr LinearColor IconColor{0.9f, 0.1f, 0.2f, 1.0f};

struct FakeItem {
    TrackItemId id;
    usize lane;
    TrackItemKind kind;
    double start;
    double end;
    bool readOnly = false;
    StringView name = "Bar";
    uint8 tier = 0;
    bool hasIcon = false;
    StringView toolTip = "";
    ColorRef color = ColorRef::FromTheme(ThemeSlot::White);
};

// 20 px 행 넷이다. 규칙 함수는 켠 것만 다르게 움직인다.
class FakeTracks final : public TrackLaneSource {
public:
    explicit FakeTracks(Allocator& allocator) noexcept : items(allocator) {
    }

    bool Key(uint64 id, usize lane, double time) noexcept {
        return Add({TrackItemId{id}, lane, TrackItemKind::Key, time, time});
    }

    bool Bar(uint64 id, usize lane, double start, double end, bool readOnly = false) noexcept {
        return Add({TrackItemId{id}, lane, TrackItemKind::Bar, start, end, readOnly});
    }

    bool Add(const FakeItem& item) noexcept {
        ++revision;
        return static_cast<bool>(items.TryPushBack(item));
    }

    const FakeItem* Find(uint64 id) const noexcept {
        for (const FakeItem& item : items) {
            if (item.id == TrackItemId{id}) {
                return &item;
            }
        }

        return nullptr;
    }

    uint64 Revision() noexcept override {
        return revision;
    }

    usize LaneCount() const noexcept override {
        return laneCount;
    }

    TrackLane LaneAt(usize lane) const noexcept override {
        TrackLane style = styles[lane];
        style.height = laneHeight;
        style.readOnly = lane == readOnlyLane;
        return style;
    }

    Text LaneCaption(usize lane) const noexcept override {
        return lane == captionLane ? Text::FromValue("Caption") : Text();
    }

    Result<void> ReadItems(usize lane, const Interval<double>& time,
                           Array<TrackItem>& out) noexcept override {
        ++reads;
        for (const FakeItem& item : items) {
            if (item.lane == lane && item.end >= time.min && item.start <= time.max) {
                if (auto added = out.TryPushBack(Read(item)); !added) {
                    return added;
                }
            }
        }

        return Result<void>::Success();
    }

    Result<usize> FindItem(TrackItemId id, TrackItem& out) noexcept override {
        const FakeItem* item = Find(static_cast<uint64>(id));
        if (item == nullptr) {
            return Result<usize>::Failure(ErrorCode::NotFound);
        }

        out = Read(*item);
        return Result<usize>::Success(item->lane);
    }

    Result<void> MoveItems(Span<const TrackItemPlace> places, EditChange change) noexcept override {
        if (failMoves) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        if (change == EditChange::Final && failFinals > 0) {
            --failFinals;
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        for (const TrackItemPlace& place : places) {
            if (Find(static_cast<uint64>(place.id)) == nullptr) {
                return Result<void>::Failure(ErrorCode::NotFound);
            }
        }

        for (const TrackItemPlace& place : places) {
            for (FakeItem& item : items) {
                if (item.id == place.id) {
                    item.lane = place.lane;
                    item.start = math::Clamp(place.start, earliest, latest);
                    item.end = math::Clamp(place.end, earliest, latest);
                }
            }
        }

        ++revision;
        finals += change == EditChange::Final ? 1 : 0;
        return Result<void>::Success();
    }

    Result<void> RemoveItems(Span<const TrackItemId> removed) noexcept override {
        for (const TrackItemId id : removed) {
            for (usize i = 0; i < items.Size(); ++i) {
                if (items[i].id == id) {
                    (void)items.TryRemoveAt(i);
                    break;
                }
            }
        }

        ++revision;
        return Result<void>::Success();
    }

    bool CanMove(TrackItemId pressed, TrackItemId id, TrackItemPart) noexcept override {
        const FakeItem* first = Find(static_cast<uint64>(pressed));
        const FakeItem* item = Find(static_cast<uint64>(id));
        return id != pinned &&
               (!movesSameKind || first == nullptr || (item && item->kind == first->kind));
    }

    bool CanMoveToLane(TrackItemId id, usize lane) noexcept override {
        ++laneAsks;
        return Find(static_cast<uint64>(id)) != nullptr && lane < movableLanes;
    }

    Result<void> ReadSnapTimes(TrackItemId pressed, Array<TrackSnapTime>& out) noexcept override {
        snapPressed = pressed;
        for (const FakeItem& item : items) {
            for (const double time : {item.start, item.end}) {
                if (auto added = snaps ? out.TryPushBack({time, item.id}) : Result<void>::Success();
                    !added) {
                    return added;
                }
            }
        }

        return Result<void>::Success();
    }

    void KeepRequired(Array<TrackItemId>& removed) noexcept override {
        if (const usize at = removed.Find(required); at != Array<TrackItemId>::NotFound) {
            (void)removed.TryRemoveAt(at);
        }
    }

    Result<void> PaintLane(usize lane, PaintList&, const Geometry& area,
                           const Interval<double>& time, int32) noexcept override {
        ++paints;
        paintedLane = lane;
        paintedSize = area.size;
        paintedTime = time;
        return Result<void>::Success();
    }

    static TrackItem Read(const FakeItem& item) noexcept {
        TrackItem read;
        read.id = item.id;
        read.kind = item.kind;
        read.start = item.start;
        read.end = item.end;
        read.readOnly = item.readOnly;
        read.name = Text::FromValue(item.name);
        read.tier = item.tier;
        read.color = item.color;
        if (!item.toolTip.IsEmpty()) {
            read.toolTip = Text::FromValue(item.toolTip);
        }

        if (item.hasIcon) {
            read.iconColor = ColorRef::Specified(IconColor);
            read.icon = VectorImageKey::FromPath("Common/Warning");
        }

        return read;
    }

    Array<FakeItem> items;
    TrackLane styles[4];
    float laneHeight = 20;
    usize laneCount = 4;
    usize readOnlyLane = 3;
    uint64 revision = 1;
    int32 reads = 0;
    int32 finals = 0;
    bool failMoves = false;
    // 다음 확정 쓰기를 이만큼 거절한다.
    int32 failFinals = 0;

    // 누른 것과 같은 종류만 함께 옮긴다.
    bool movesSameKind = false;
    // 옮길 수 없는 항목이다.
    TrackItemId pinned = TrackItemId::None;
    // 앞의 이만큼의 행끼리 옮길 수 있다.
    usize movableLanes = 0;
    int32 laneAsks = 0;
    // 옮긴 시간을 이 안으로 자른다.
    double earliest = -1000;
    double latest = 1000;
    // 모든 항목의 처음과 끝에 붙는다.
    bool snaps = false;
    // 마지막으로 붙을 시간을 물을 때 누른 항목이다.
    TrackItemId snapPressed = TrackItemId::None;
    // 지울 수 없는 항목이다.
    TrackItemId required = TrackItemId::None;
    int32 paints = 0;
    // 글이 있는 줄이다. 없는 줄이면 글이 없다.
    usize captionLane = NumericLimits<usize>::Max();
    usize paintedLane = 0;
    Vec2 paintedSize{};
    Interval<double> paintedTime{0, 0};
};

// 글 하나를 8×8 px 그림 하나로 그린다. 다른 대역은 그림이 없어 글을 그렸는지 볼 수 없다.
class DrawnTextShaper final : public TextShaper {
public:
    Result<void> ShapeStyled(TextLabel& label, StringView resolved,
                             const FontStyle&) noexcept override {
        return Draw(label, resolved);
    }

    Result<void> Shape(TextLabel& label, const Text& text, float) noexcept override {
        TextPersistentView view;
        auto got = text.TryGetPersistentForm(view);
        return got ? Draw(label, view.source) : Move(got);
    }

private:
    static constexpr float DrawnSize = 8;

    static Result<void> Draw(TextLabel& label, StringView source) noexcept {
        const text::TextCluster cluster[] = {{.byteEnd = source.ByteCount(), .advance = DrawnSize}};
        const LabelGlyph glyph[] = {{0, {{}, {DrawnSize, DrawnSize}, {1, 1}, {{}, {1, 1}}}}};
        return label.SetShapedText(source, cluster, glyph, DrawnSize, false);
    }
};

// 400×60 픽셀에 0–10초, 10 fps다: 1초 = 40 px, 한 프레임 = 4 px. 20 px 행 넷 가운데 셋이 보인다.
// 행 0: 막대 1(1–4초)과 막대 2(5–6초). 행 1: 키 10(1초)·11(2초)·12(3초). 행 2: 읽기 전용 막대
// 3(1–2초).
struct TrackBench {
    SystemAllocator allocator;
    Application app{allocator};
    EditLog log;
    FakeTracks tracks{allocator};
    SharedPtr<TimeScale> scale;
    SharedPtr<TrackLaneView> view;
    // 만들기 전에 켜면 글마다 그림 하나를 그린다.
    bool drawsText = false;

    // 항목을 채우고 만든다.
    bool Make() noexcept {
        return tracks.Bar(1, 0, 1, 4) && tracks.Bar(2, 0, 5, 6) && tracks.Key(10, 1, 1) &&
               tracks.Key(11, 1, 2) && tracks.Key(12, 1, 3) && tracks.Bar(3, 2, 1, 2, true) &&
               MakeView();
    }

    // 지금 tracks에 든 것만으로 만든다.
    bool MakeView() noexcept {
        auto plain = SharedPtr<RichTestShaper>::TryMake(allocator, allocator);
        auto drawn = SharedPtr<DrawnTextShaper>::TryMake(allocator);
        auto host = SharedPtr<Overlay>::TryMake(allocator, allocator);
        auto axis = SharedPtr<TimeScale>::TryMake(allocator, allocator);
        if (!plain || !drawn || !host || !axis) {
            return false;
        }

        SharedPtr<TextShaper> shaper = plain.Value();
        if (drawsText) {
            shaper = drawn.Value();
        }

        scale = axis.Value();
        auto made = SharedPtr<TrackLaneView>::TryMake(allocator, allocator, shaper);
        if (!made ||
            !scale->SetFormat({TimeDisplay::Frames, FrameRate::TryCreate(10, 1).Value()}) ||
            !scale->SetRange({0, 10}) ||
            !made.Value()->Initialize(
                {.scale = scale, .source = &tracks, .fontSize = 8, .listener = &log}) ||
            !host.Value()->TryAddChild(made.Value())) {
            return false;
        }

        view = made.Value();
        app.SetRoot(host.Value());
        return Paint();
    }

    bool Paint() noexcept {
        return static_cast<bool>(app.UpdatePaintCache(Geometry::Root({400, 60}, {}), 1));
    }

    bool Send(PointerEventType type, Vec2 at, input::MouseButton button = input::MouseButton::Left,
              float wheel = 0) noexcept {
        PointerEvent event{type, at};
        event.button = button;
        event.wheel = wheel;
        return static_cast<bool>(app.RoutePointer(event)) && Paint();
    }

    bool Click(Vec2 at, input::MouseButton button = input::MouseButton::Left) noexcept {
        return Send(PointerEventType::Down, at, button) && Send(PointerEventType::Up, at, button);
    }

    bool Drag(Vec2 from, Vec2 to) noexcept {
        return Send(PointerEventType::Down, from) && Send(PointerEventType::Move, to) &&
               Send(PointerEventType::Up, to);
    }

    bool Key(input::Key key, bool down = true) noexcept {
        return static_cast<bool>(app.RouteKey(0, down ? input::InputEvent::KeyDown(key)
                                                      : input::InputEvent::KeyUp(key)));
    }

    bool Tap(input::Key key) noexcept {
        return Key(key) && Key(key, false) && Paint();
    }

    // 붙이거나 줄을 바꾸는 시험이 프레임 맞춤과 섞이지 않게 한다.
    bool MakeWithoutFrames() noexcept {
        if (!Make()) {
            return false;
        }

        scale->SetWholeFrames(false);
        return Paint();
    }

    usize Lane(uint64 id) const noexcept {
        const FakeItem* item = tracks.Find(id);
        return item ? item->lane : tracks.items.Size();
    }

    TrackHit Hit(float x, float y) const noexcept {
        return view->HitTest({x, y});
    }

    // 그린 것 가운데 왼쪽 위가 at이고 크기가 size인 상자가 있는지다.
    bool Paints(Vec2 at, Vec2 size) noexcept {
        PaintList list(allocator);
        CHECK(view->OnPaint(list, 0));
        for (const PaintBox& box : list.Boxes()) {
            const Vec2 painted = box.geometry.render.Apply({0, 0});
            if (Near(painted.x, at.x) && Near(painted.y, at.y) &&
                Near(box.geometry.size.x, size.x) && Near(box.geometry.size.y, size.y)) {
                return true;
            }
        }

        return false;
    }

    bool Selected(uint64 id) const noexcept {
        return view->IsSelected(TrackItemId{id});
    }

    double Start(uint64 id) const noexcept {
        const FakeItem* item = tracks.Find(id);
        return item ? item->start : -1;
    }

    double End(uint64 id) const noexcept {
        const FakeItem* item = tracks.Find(id);
        return item ? item->end : -1;
    }
};

} // namespace rocks::ui::track_lane_test_support
