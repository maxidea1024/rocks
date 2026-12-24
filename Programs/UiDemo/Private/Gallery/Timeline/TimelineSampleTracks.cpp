#include "TimelineSampleTracks.h"

#include <Core/Math/MathUtility.h>

namespace rocks::ui::gallery {

namespace {

constexpr LinearColor CameraColor{0.30f, 0.32f, 0.36f, 1};
constexpr LinearColor AnimationColor{0.10f, 0.35f, 0.60f, 1};
constexpr LinearColor TransformColor{0.75f, 0.20f, 0.10f, 1};
constexpr LinearColor LightColor{0.80f, 0.55f, 0.05f, 1};
constexpr LinearColor AudioColor{0.10f, 0.40f, 0.18f, 1};
constexpr LinearColor SubtitleColor{0.35f, 0.20f, 0.45f, 1};

struct SampleBar {
    usize lane;
    double start;
    double end;
    LinearColor color;
    StringView name;
};

constexpr SampleBar SampleBars[] = {
    {0, 0, 3.5, CameraColor, "Wide Shot"},
    {0, 3.5, 6, CameraColor, "Close Up"},
    {0, 6, 10, CameraColor, "Crane"},
    {1, 0.5, 3, AnimationColor, "Walk"},
    {1, 3, 4.2, AnimationColor, "Turn"},
    {1, 4.2, 8.5, AnimationColor, "Run"},
    {4, 0, 9.5, AudioColor, "Ambient Forest"},
    {5, 1, 3, SubtitleColor, "The bridge is out."},
    {5, 5, 7.5, SubtitleColor, "Follow the river."},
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

} // namespace

TimelineSampleTracks::TimelineSampleTracks(Allocator& allocator) noexcept : items_(allocator) {
}

Result<void> TimelineSampleTracks::Fill() noexcept {
    const auto next = [this]() noexcept { return TrackItemId{items_.Size() + 1}; };
    for (const SampleBar& bar : SampleBars) {
        if (auto added = items_.TryPushBack({next(), bar.lane, TrackItemKind::Bar, bar.start,
                                             bar.end, bar.color, CurveInterp::Cubic, bar.name});
            !added) {
            return added;
        }
    }

    for (const SampleMark& key : SampleKeys) {
        const LinearColor color = key.lane == 2 ? TransformColor : LightColor;
        if (auto added = items_.TryPushBack(
                {next(), key.lane, TrackItemKind::Key, key.time, key.time, color, key.interp, {}});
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
    return {.height = LaneHeight, .readOnly = lane == LockedLane};
}

TrackItem TimelineSampleTracks::Read(const Item& item) noexcept {
    TrackItem read;
    read.id = item.id;
    read.kind = item.kind;
    read.start = item.start;
    read.end = item.end;
    read.color = item.color;
    read.interp = item.interp;
    if (!item.name.IsEmpty()) {
        read.name = Text::FromValue(item.name);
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

        if (!math::IsFinite(place.start) || !math::IsFinite(place.end) || place.end < place.start) {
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

} // namespace rocks::ui::gallery
