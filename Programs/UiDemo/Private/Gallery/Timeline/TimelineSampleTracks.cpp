#include "TimelineSampleTracks.h"

#include <Core/Math/MathUtility.h>
#include <Localization/Loc.h>
#include <UiCore/PaintList.h>

#include <Base/InitializerList.h>

namespace rocks::ui::gallery {

namespace {

constexpr LinearColor CameraColor{0.30f, 0.32f, 0.36f, 1};
constexpr LinearColor AnimationColor{0.10f, 0.35f, 0.60f, 1};
constexpr LinearColor TransformColor{0.75f, 0.20f, 0.10f, 1};
constexpr LinearColor LightColor{0.80f, 0.55f, 0.05f, 1};
constexpr LinearColor AudioColor{0.10f, 0.40f, 0.18f, 1};
constexpr LinearColor SubtitleColor{0.35f, 0.20f, 0.45f, 1};
constexpr LinearColor SectionColor{0.05f, 0.30f, 0.28f, 1};
constexpr LinearColor EventColor{0.55f, 0.12f, 0.30f, 1};
constexpr LinearColor LoudnessColor{0.10f, 0.40f, 0.18f, 1};
// 소리 크기의 막대 하나의 길이(초)다.
constexpr double LoudnessStep = 0.25;
constexpr double LoudnessEnd = 9.5;

struct SampleBar {
    usize lane;
    double start;
    double end;
    LinearColor color;
    StringView name;
    uint8 tier = 0;
};

constexpr SampleBar SampleBars[] = {
    {0, 0, 3.5, CameraColor, "Wide Shot"},
    {0, 3.5, 6, CameraColor, "Close Up"},
    {0, 6, 10, CameraColor, "Crane"},
    {1, 0.5, 3, AnimationColor, "Walk"},
    {1, 3, 4.2, AnimationColor, "Turn", 1},
    {1, 4.2, 8.5, AnimationColor, "Run"},
    {4, 0, 9.5, AudioColor, "Ambient Forest"},
    {5, 1, 3, SubtitleColor, "The bridge is out."},
    {5, 5, 7.5, SubtitleColor, "Follow the river."},
    {8, 2.2, 3.4, EventColor, "Trail"},
};

struct SampleMark {
    usize lane;
    double time;
    CurveInterp interp;
};

constexpr SampleMark SampleKeys[] = {
    {2, 0.5, CurveInterp::Cubic},  {2, 2, CurveInterp::Cubic},    {2, 3, CurveInterp::Linear},
    {2, 4.2, CurveInterp::Cubic},  {2, 6, CurveInterp::Constant}, {2, 8.5, CurveInterp::Cubic},
    {3, 1, CurveInterp::Constant}, {3, 3.5, CurveInterp::Linear}, {3, 6, CurveInterp::Linear},
};

constexpr TextLiteral SectionIconText =
    Loc("Gallery.Timeline.SectionIcon", "This section loops",
        {.note = "Tooltip of the icon on a timeline section in the UI gallery."});

struct SampleSection {
    double time;
    StringView name;
    bool loops;
};

constexpr SampleSection SampleSections[] = {
    {0, "Intro", false}, {3, "Loop", true}, {8.5, "Outro", false}};

struct SampleEvent {
    usize lane;
    double time;
    StringView name;
};

constexpr SampleEvent SampleEvents[] = {
    {7, 1, "Footstep Left"}, {7, 1.8, "Footstep Right"}, {7, 5, "Hit"}, {8, 5, "Dust"}};

} // namespace

TimelineSampleTracks::TimelineSampleTracks(Allocator& allocator) noexcept : items_(allocator) {
}

Result<void> TimelineSampleTracks::Add(const Item& item) noexcept {
    auto added = items_.TryPushBack(item);
    if (added) {
        items_[items_.Size() - 1].id = TrackItemId{items_.Size()};
    }

    return added;
}

Result<void> TimelineSampleTracks::Fill() noexcept {
    for (const SampleBar& bar : SampleBars) {
        if (auto added = Add({.lane = bar.lane,
                              .kind = TrackItemKind::Bar,
                              .start = bar.start,
                              .end = bar.end,
                              .color = bar.color,
                              .name = bar.name,
                              .tier = bar.tier});
            !added) {
            return added;
        }
    }

    for (const SampleMark& key : SampleKeys) {
        const LinearColor color = key.lane == 2 ? TransformColor : LightColor;
        if (auto added = Add({.lane = key.lane,
                              .kind = TrackItemKind::Key,
                              .start = key.time,
                              .end = key.time,
                              .color = color,
                              .interp = key.interp});
            !added) {
            return added;
        }
    }

    for (const SampleSection& section : SampleSections) {
        if (auto added = Add({.lane = SectionLane,
                              .kind = TrackItemKind::Marker,
                              .start = section.time,
                              .end = section.time,
                              .color = SectionColor,
                              .name = section.name,
                              .icon = section.loops ? VectorImageKey::FromPath("Common/Refresh")
                                                    : VectorImageKey{}});
            !added) {
            return added;
        }
    }

    for (const SampleEvent& event : SampleEvents) {
        if (auto added = Add({.lane = event.lane,
                              .kind = TrackItemKind::Key,
                              .start = event.time,
                              .end = event.time,
                              .color = EventColor,
                              .name = event.name});
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

uint64 TimelineSampleTracks::Revision() noexcept {
    return revision_;
}

usize TimelineSampleTracks::LaneCount() const noexcept {
    return LaneTotal;
}

TrackLane TimelineSampleTracks::LaneAt(usize lane) const noexcept {
    const bool isEvent = lane == FirstEventLane || lane == LastEventLane;
    return {.height = LaneHeightOf(lane),
            .readOnly = lane == LockedLane,
            .tiers = static_cast<uint8>(lane == AnimationLane ? 2 : 1),
            .keyNames = isEvent,
            .hasMarkers = lane == SectionLane,
            .keepOverlappedKeys = isEvent,
            .sourcePainted = lane == PaintedLane};
}

TrackItem TimelineSampleTracks::Read(const Item& item) noexcept {
    TrackItem read;
    read.id = item.id;
    read.kind = item.kind;
    read.start = item.start;
    read.end = item.end;
    read.color = ColorRef::Specified(item.color);
    read.interp = item.interp;
    if (!item.name.IsEmpty()) {
        read.name = Text::FromValue(item.name);
    }

    read.tier = item.tier;
    read.icon = item.icon;
    if (!item.icon.IsNull()) {
        read.iconToolTip = Text(SectionIconText);
    }

    return read;
}

usize TimelineSampleTracks::IndexOf(TrackItemId id) const noexcept {
    for (usize i = 0; i < items_.Size(); ++i) {
        if (items_[i].id == id) {
            return i;
        }
    }

    return items_.Size();
}

Result<void> TimelineSampleTracks::ReadItems(usize lane, const Interval<double>& time,
                                             Array<TrackItem>& out) noexcept {
    for (const Item& item : items_) {
        if (item.lane != lane || item.end < time.min || item.start > time.max) {
            continue;
        }

        if (auto added = out.TryPushBack(Read(item)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<usize> TimelineSampleTracks::FindItem(TrackItemId id, TrackItem& out) noexcept {
    const usize index = IndexOf(id);
    if (index == items_.Size()) {
        return Result<usize>::Failure(ErrorCode::NotFound);
    }

    out = Read(items_[index]);
    return Result<usize>::Success(items_[index].lane);
}

Result<void> TimelineSampleTracks::MoveItems(Span<const TrackItemPlace> places,
                                             EditChange) noexcept {
    // 하나라도 틀리면 아무것도 바꾸지 않는다.
    for (const TrackItemPlace& place : places) {
        const usize index = IndexOf(place.id);
        if (index == items_.Size()) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        if (!math::IsFinite(place.start) || !math::IsFinite(place.end) || place.end < place.start ||
            place.lane >= LaneTotal) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (items_[index].lane == LockedLane) {
            return Result<void>::Failure(ErrorCode::Unsupported);
        }
    }

    for (const TrackItemPlace& place : places) {
        Item& item = items_[IndexOf(place.id)];
        item.start = place.start;
        item.end = place.end;
        item.lane = place.lane;
    }

    ++revision_;
    return Result<void>::Success();
}

Result<void> TimelineSampleTracks::RemoveItems(Span<const TrackItemId> items) noexcept {
    for (const TrackItemId id : items) {
        const usize index = IndexOf(id);
        if (index == items_.Size()) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        if (items_[index].lane == LockedLane) {
            return Result<void>::Failure(ErrorCode::Unsupported);
        }
    }

    for (const TrackItemId id : items) {
        if (const usize index = IndexOf(id); index != items_.Size()) {
            (void)items_.TryRemoveAt(index);
        }
    }

    ++revision_;
    return Result<void>::Success();
}

bool TimelineSampleTracks::CanMove(TrackItemId pressed, TrackItemId item, TrackItemPart) noexcept {
    const usize first = IndexOf(pressed);
    const usize index = IndexOf(item);
    return first == items_.Size() || index == items_.Size() ||
           items_[first].kind == items_[index].kind;
}

bool TimelineSampleTracks::CanMoveToLane(TrackItemId item, usize lane) noexcept {
    const auto isEventLane = [](usize at) noexcept {
        return at >= FirstEventLane && at <= LastEventLane;
    };
    const usize index = IndexOf(item);
    return index != items_.Size() && isEventLane(items_[index].lane) && isEventLane(lane);
}

Result<void> TimelineSampleTracks::ReadSnapTimes(TrackItemId, Array<TrackSnapTime>& out) noexcept {
    for (const Item& item : items_) {
        for (const double time : {item.start, item.end}) {
            if (auto added = out.TryPushBack({time, item.id}); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

void TimelineSampleTracks::KeepRequired(Array<TrackItemId>& items) noexcept {
    // 구간 표시를 모두 지우려 하면 첫 표시를 남긴다.
    usize first = items_.Size();
    for (usize i = 0; i < items_.Size(); ++i) {
        if (items_[i].lane != SectionLane) {
            continue;
        }

        if (items.Find(items_[i].id) == Array<TrackItemId>::NotFound) {
            return;
        }

        if (first == items_.Size() || items_[i].start < items_[first].start) {
            first = i;
        }
    }

    if (first != items_.Size()) {
        (void)items.TryRemoveAt(items.Find(items_[first].id));
    }
}

Result<void> TimelineSampleTracks::PaintLane(usize, PaintList& list, const Geometry& area,
                                             const Interval<double>& time, int32 layer) noexcept {
    // 견본이라 소리 크기를 계산으로 만든다.
    const double perSecond = static_cast<double>(area.size.x) / time.Size();
    const double first = math::Max(math::Floor(time.min / LoudnessStep), 0.0);
    const Brush solid{.mode = BrushMode::Image};
    for (double step = first; step * LoudnessStep < math::Min(time.max, LoudnessEnd); ++step) {
        const float loudness = 0.55f + 0.4f * math::Sin(static_cast<float>(step) * 0.9f);
        const Vec2 size{static_cast<float>(LoudnessStep * perSecond) - 1, area.size.y * loudness};
        if (size.x <= 0) {
            break;
        }

        const float left = static_cast<float>((step * LoudnessStep - time.min) * perSecond);
        if (auto painted = list.TryAddBrush(
                area.MakeChild(size, {1, 0, 0, 1, left, area.size.y - size.y}, {}, {}), solid,
                LoudnessColor, layer);
            !painted) {
            return painted;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::ui::gallery
