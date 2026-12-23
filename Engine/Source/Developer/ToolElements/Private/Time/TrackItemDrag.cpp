#include "TrackItemDrag.h"

#include "../Editing/OverlappedKeys.h"

#include <Core/Math/MathUtility.h>
#include <ToolElements/Time/TimeScale.h>

namespace rocks::ui {

TrackItemDrag::TrackItemDrag(Allocator& allocator) noexcept
    : allocator_(allocator), origins_(allocator), start_(allocator), last_(allocator) {
}

bool TrackItemDrag::IsEmpty() const noexcept {
    return start_.IsEmpty();
}

Result<void> TrackItemDrag::Begin(TrackLaneSource& source, const HashSet<TrackItemId>& selection,
                                  TrackItemPart part) noexcept {
    Clear();
    source_ = &source;
    part_ = part;
    auto reserved = origins_.TryReserve(selection.Count());
    if (reserved) {
        reserved = start_.TryReserve(selection.Count());
    }

    if (reserved) {
        reserved = last_.TryReserve(selection.Count());
    }

    if (!reserved) {
        return reserved;
    }

    selection.ForEach([&](TrackItemId id) noexcept {
        TrackItem item;
        const auto lane = source.FindItem(id, item);
        if (!lane || item.readOnly || source.LaneAt(lane.Value()).readOnly ||
            (part != TrackItemPart::Body && item.kind != TrackItemKind::Bar)) {
            return;
        }

        (void)origins_.TryPushBack({lane.Value(), item.kind});
        (void)start_.TryPushBack({id, item.start, item.end});
        (void)last_.TryPushBack({id, item.start, item.end});
    });
    return Result<void>::Success();
}

Result<void> TrackItemDrag::Move(const TimeScale& scale, double seconds,
                                 EditChange change) noexcept {
    const double shortest = scale.Format().ShortestStep();
    for (usize i = 0; i < start_.Size(); ++i) {
        const TrackItemPlace& start = start_[i];
        TrackItemPlace& last = last_[i];
        last = start;
        // 움직이지 않은 항목은 프레임에 맞추지도 않는다.
        if (seconds == 0) {
            continue;
        }

        switch (part_) {
        case TrackItemPart::Body:
            last.start = scale.Snap(start.start + seconds);
            last.end = origins_[i].kind == TrackItemKind::Key
                           ? last.start
                           : last.start + (start.end - start.start);
            break;
        case TrackItemPart::Start:
            last.start = math::Min(scale.Snap(start.start + seconds), start.end - shortest);
            break;
        case TrackItemPart::End:
            last.end = math::Max(scale.Snap(start.end + seconds), start.start + shortest);
            break;
        }
    }

    return source_->MoveItems(last_.View(), change);
}

Result<void> TrackItemDrag::Finish() noexcept {
    return source_->MoveItems(last_.View(), EditChange::Final);
}

Result<void> TrackItemDrag::Cancel() noexcept {
    return IsEmpty() ? Result<void>::Success()
                     : source_->MoveItems(start_.View(), EditChange::Final);
}

void TrackItemDrag::Clear() noexcept {
    origins_.Clear();
    start_.Clear();
    last_.Clear();
    source_ = nullptr;
}

Result<void> TrackItemDrag::RemoveOverlapped() noexcept {
    HashSet<usize> done(allocator_);
    for (const Origin& origin : origins_) {
        if (origin.kind != TrackItemKind::Key || done.Contains(origin.lane)) {
            continue;
        }

        if (auto added = done.Add(origin.lane); !added) {
            return Result<void>::Failure(added.Error());
        }

        if (auto removed = RemoveOverlappedIn(origin.lane); !removed) {
            return removed;
        }
    }

    return Result<void>::Success();
}

Result<void> TrackItemDrag::RemoveOverlappedIn(usize lane) noexcept {
    HashSet<TrackItemId> moved(allocator_);
    Interval<double> reach(0, 0);
    for (usize i = 0; i < last_.Size(); ++i) {
        // 시간이 그대로면 이 끌기가 겹치게 한 것이 아니다.
        if (origins_[i].lane != lane || origins_[i].kind != TrackItemKind::Key ||
            last_[i].start == start_[i].start) {
            continue;
        }

        reach = moved.IsEmpty() ? Interval<double>(last_[i].start, last_[i].start)
                                : reach.ExpandedToInclude(last_[i].start);
        if (auto added = moved.Add(last_[i].id); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    if (moved.IsEmpty()) {
        return Result<void>::Success();
    }

    Array<TrackItem> items(allocator_);
    if (auto read = source_->ReadItems(
            lane, {reach.min - KeyOverlapTime, reach.max + KeyOverlapTime}, items);
        !read) {
        return read;
    }

    struct Key {
        TrackItemId id;
        double time;
        usize order;
    };
    Array<Key> keys(allocator_);
    for (const TrackItem& item : items) {
        if (item.kind != TrackItemKind::Key) {
            continue;
        }

        if (auto added = keys.TryPushBack({item.id, item.start, keys.Size()}); !added) {
            return added;
        }
    }

    // 읽은 순서는 그리는 순서라 시간 순서가 아닐 수 있다.
    keys.Sort([](const Key& left, const Key& right) noexcept {
        return left.time < right.time || (left.time == right.time && left.order < right.order);
    });
    Array<TrackItemId> removed(allocator_);
    auto collected = VisitOverlappedKeys(
        keys.Size(), [&](usize i) noexcept { return keys[i].time; },
        [&](usize i) noexcept { return moved.Contains(keys[i].id); },
        [&](usize i) noexcept { return removed.TryPushBack(keys[i].id); });
    return collected && !removed.IsEmpty() ? source_->RemoveItems(removed.View())
                                           : rocks::Move(collected);
}

} // namespace rocks::ui
