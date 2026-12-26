#include "TrackItemDrag.h"

#include "../Editing/OverlappedKeys.h"

#include <Core/Containers/HashMap.h>
#include <Core/Math/MathUtility.h>
#include <ToolElements/Time/TimeScale.h>

namespace rocks::ui {

TrackItemDrag::TrackItemDrag(Allocator& allocator) noexcept
    : allocator_(allocator), kinds_(allocator), start_(allocator), last_(allocator),
      moving_(allocator) {
}

bool TrackItemDrag::IsEmpty() const noexcept {
    return start_.IsEmpty();
}

Result<void> TrackItemDrag::Begin(TrackLaneSource& source, const HashSet<TrackItemId>& selection,
                                  TrackItemId pressed, TrackItemPart part) noexcept {
    Clear();
    source_ = &source;
    part_ = part == TrackItemPart::Icon ? TrackItemPart::Body : part;
    auto reserved = kinds_.TryReserve(selection.Count());
    if (reserved) {
        reserved = start_.TryReserve(selection.Count());
    }

    if (reserved) {
        reserved = last_.TryReserve(selection.Count());
    }

    if (reserved) {
        reserved = moving_.Reserve(selection.Count());
    }

    if (!reserved) {
        return reserved;
    }

    selection.ForEach([&](TrackItemId id) noexcept {
        TrackItem item;
        const auto lane = source.FindItem(id, item);
        if (!lane || item.readOnly || source.LaneAt(lane.Value()).readOnly ||
            (part_ != TrackItemPart::Body && item.kind != TrackItemKind::Bar) ||
            !source.CanMove(pressed, id, part_)) {
            return;
        }

        (void)kinds_.TryPushBack(item.kind);
        (void)start_.TryPushBack({id, item.start, item.end, lane.Value()});
        (void)last_.TryPushBack({id, item.start, item.end, lane.Value()});
        (void)moving_.Add(id);
    });
    // 누른 것은 제자리에 있고 나머지만 움직이면 무엇을 끄는지 알 수 없다.
    if (pressed != TrackItemId::None && !Contains(pressed)) {
        Clear();
    }

    return Result<void>::Success();
}

bool TrackItemDrag::Contains(TrackItemId id) const noexcept {
    return moving_.Contains(id);
}

const TrackItemPlace* TrackItemDrag::StartOf(TrackItemId id) const noexcept {
    for (const TrackItemPlace& place : start_) {
        if (place.id == id) {
            return &place;
        }
    }

    return nullptr;
}

int64 TrackItemDrag::FitLanes(int64 lanes) noexcept {
    const auto fits = [&](const TrackItemPlace& place, int64 moved) noexcept {
        const int64 target = static_cast<int64>(place.lane) + moved;
        if (target < 0 || target >= static_cast<int64>(source_->LaneCount())) {
            return false;
        }

        const usize lane = static_cast<usize>(target);
        return !source_->LaneAt(lane).readOnly && source_->CanMoveToLane(place.id, lane);
    };
    const int64 step = lanes > 0 ? 1 : -1;
    for (; lanes != 0; lanes -= step) {
        bool all = true;
        for (usize i = 0; all && i < start_.Size(); ++i) {
            all = fits(start_[i], lanes);
        }

        if (all) {
            break;
        }
    }

    return lanes;
}

Result<void> TrackItemDrag::Move(const TimeScale& scale, const TrackDragStep& step,
                                 EditChange change) noexcept {
    const auto fit = [&](double time) noexcept { return step.isExact ? time : scale.Snap(time); };
    const double seconds = step.seconds;
    const int64 lanes = part_ == TrackItemPart::Body ? FitLanes(step.lanes) : 0;
    const double shortest = scale.Format().ShortestStep();
    for (usize i = 0; i < start_.Size(); ++i) {
        const TrackItemPlace& start = start_[i];
        TrackItemPlace& last = last_[i];
        last = start;
        last.lane = static_cast<usize>(static_cast<int64>(start.lane) + lanes);
        // 움직이지 않은 항목은 프레임에 맞추지도 않는다.
        if (seconds == 0) {
            continue;
        }

        switch (part_) {
        case TrackItemPart::Body:
        case TrackItemPart::Icon:
            last.start = fit(start.start + seconds);
            last.end = kinds_[i] == TrackItemKind::Bar ? last.start + (start.end - start.start)
                                                       : last.start;
            break;
        case TrackItemPart::Start:
            last.start = math::Min(fit(start.start + seconds), start.end - shortest);
            break;
        case TrackItemPart::End:
            last.end = math::Max(fit(start.end + seconds), start.start + shortest);
            break;
        }
    }

    return Write(false, change);
}

bool TrackItemDrag::HasMoved() const noexcept {
    for (usize i = 0; i < start_.Size(); ++i) {
        if (last_[i].start != start_[i].start || last_[i].end != start_[i].end ||
            last_[i].lane != start_[i].lane) {
            return true;
        }
    }

    return false;
}

Result<void> TrackItemDrag::Write(bool restore, EditChange change) noexcept {
    const Array<TrackItemPlace>& places = restore ? start_ : last_;
    if (places.IsEmpty()) {
        return Result<void>::Success();
    }

    auto written = source_->MoveItems(places.View(), change);
    if (written || written.Error() != ErrorCode::NotFound) {
        return written;
    }

    // 끄는 동안 밖에서 지운 항목이 있다. 그것만 빼고 나머지를 옮긴다.
    const usize before = start_.Size();
    TrackItem item;
    for (usize i = before; i > 0; --i) {
        if (source_->FindItem(start_[i - 1].id, item)) {
            continue;
        }

        (void)kinds_.TryRemoveAt(i - 1);
        (void)start_.TryRemoveAt(i - 1);
        (void)last_.TryRemoveAt(i - 1);
    }

    if (start_.IsEmpty()) {
        return Result<void>::Success();
    }

    return start_.Size() == before ? rocks::Move(written)
                                   : source_->MoveItems(places.View(), change);
}

Result<void> TrackItemDrag::Finish() noexcept {
    return Write(false, EditChange::Final);
}

Result<void> TrackItemDrag::Cancel() noexcept {
    return Write(true, EditChange::Final);
}

void TrackItemDrag::Clear() noexcept {
    kinds_.Clear();
    start_.Clear();
    last_.Clear();
    moving_.Clear();
    source_ = nullptr;
}

Result<void> TrackItemDrag::RemoveOverlapped() noexcept {
    HashSet<usize> done(allocator_);
    for (usize i = 0; i < last_.Size(); ++i) {
        const usize lane = last_[i].lane;
        if (kinds_[i] != TrackItemKind::Key || done.Contains(lane) ||
            source_->LaneAt(lane).keepOverlappedKeys) {
            continue;
        }

        if (auto added = done.Add(lane); !added) {
            return Result<void>::Failure(added.Error());
        }

        if (auto removed = RemoveOverlappedIn(lane); !removed) {
            return removed;
        }
    }

    return Result<void>::Success();
}

Result<void> TrackItemDrag::RemoveOverlappedIn(usize lane) noexcept {
    // 옮긴 키의 처음 시간이다.
    HashMap<TrackItemId, double> moved(allocator_);
    Interval<double> reach(0, 0);
    for (usize i = 0; i < last_.Size(); ++i) {
        // 자리가 그대로면 이 끌기가 겹치게 한 것이 아니다.
        if (last_[i].lane != lane || kinds_[i] != TrackItemKind::Key ||
            (last_[i].start == start_[i].start && last_[i].lane == start_[i].lane)) {
            continue;
        }

        reach = moved.IsEmpty() ? Interval<double>(last_[i].start, last_[i].start)
                                : reach.ExpandedToInclude(last_[i].start);
        if (auto added = moved.Insert(last_[i].id, start_[i].start); !added) {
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
        bool readOnly;
    };
    Array<Key> keys(allocator_);
    for (const TrackItem& item : items) {
        if (item.kind != TrackItemKind::Key) {
            continue;
        }

        if (auto added = keys.TryPushBack({item.id, item.start, keys.Size(), item.readOnly});
            !added) {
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
        [&](usize i) noexcept {
            const double* from = moved.Find(keys[i].id);
            return from ? Optional<double>(*from) : Optional<double>();
        },
        [&](usize i) noexcept {
            // 읽기 전용 키는 겹쳐도 지우지 못한다.
            return keys[i].readOnly ? Result<void>::Success() : removed.TryPushBack(keys[i].id);
        });
    if (collected) {
        source_->KeepRequired(removed);
    }

    return collected && !removed.IsEmpty() ? source_->RemoveItems(removed.View())
                                           : rocks::Move(collected);
}

} // namespace rocks::ui
