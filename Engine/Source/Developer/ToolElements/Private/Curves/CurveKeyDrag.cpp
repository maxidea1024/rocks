#include "CurveKeyDrag.h"

#include "../Editing/OverlappedKeys.h"

#include <Core/Containers/HashMap.h>
#include <Core/Containers/HashSet.h>
#include <Core/Math/MathUtility.h>

namespace rocks::ui {

namespace {

// 한계에 있는 키의 바로 안쪽이다. 겹침 허용치보다 넉넉하고, 큰 시간에서도 float로 구별된다.
constexpr double LimitKeyGapTime = 1.0e-3;
constexpr double LimitKeyGapFraction = 1.0e-6;

double LimitKeyGap(double time) noexcept {
    return math::Max(LimitKeyGapTime, math::Abs(time) * LimitKeyGapFraction);
}

} // namespace

CurveKeyDrag::CurveKeyDrag(Allocator& allocator) noexcept
    : allocator_(allocator), groups_(allocator) {
}

bool CurveKeyDrag::IsEmpty() const noexcept {
    return groups_.IsEmpty();
}

usize CurveKeyDrag::CurveCount() const noexcept {
    return groups_.Size();
}

CurveId CurveKeyDrag::CurveAt(usize index) const noexcept {
    return groups_[index].curve;
}

Result<void> CurveKeyDrag::AddCurve(CurveId curve, CurveSource& source,
                                    Span<const CurveKeyView> keys) noexcept {
    if (keys.IsEmpty()) {
        return Result<void>::Success();
    }

    Group group(allocator_);
    group.curve = curve;
    group.source = &source;
    auto reserved = group.start.TryReserve(keys.Size());
    if (reserved) {
        reserved = group.last.TryReserve(keys.Size());
    }

    if (!reserved) {
        return reserved;
    }

    for (const CurveKeyView& key : keys) {
        (void)group.start.TryPushBack({key.handle, key.time, key.value});
        (void)group.last.TryPushBack({key.handle, key.time, key.value});
    }

    if (auto found = FindLimit(group); !found) {
        return found;
    }

    if (auto added = groups_.TryPushBack(rocks::Move(group)); !added) {
        return added;
    }

    MeasureReach();
    return Result<void>::Success();
}

void CurveKeyDrag::SetTimeLimit(const Optional<Interval<double>>& limit) noexcept {
    limit_ = limit;
}

Result<void> CurveKeyDrag::FindLimit(Group& group) const noexcept {
    if (!limit_) {
        return Result<void>::Success();
    }

    group.limit = *limit_;
    Array<CurveKeyView> keys(allocator_);
    HashSet<uint32> moving(allocator_);
    auto ready = group.source->ReadKeys(keys);
    for (usize i = 0; ready && i < group.start.Size(); ++i) {
        if (auto added = moving.Add(group.start[i].handle.value); !added) {
            ready = Result<void>::Failure(added.Error());
        }
    }

    if (!ready) {
        return ready;
    }

    for (const CurveKeyView& key : keys) {
        if (moving.Contains(key.handle.value)) {
            continue;
        }

        if (math::Abs(key.time - limit_->min) <= KeyOverlapTime) {
            group.limit.min = math::Max(group.limit.min, key.time + LimitKeyGap(key.time));
        }

        if (math::Abs(key.time - limit_->max) <= KeyOverlapTime) {
            group.limit.max = math::Min(group.limit.max, key.time - LimitKeyGap(key.time));
        }
    }

    // 한계가 틈보다 좁으면 피할 자리가 없다.
    if (!group.limit.IsValid()) {
        group.limit = *limit_;
    }

    return Result<void>::Success();
}

void CurveKeyDrag::MeasureReach() noexcept {
    bool any = false;
    reach_ = {0, 0};
    if (!limit_) {
        return;
    }

    for (const Group& group : groups_) {
        for (const CurveKeyMove& key : group.start) {
            // 이미 밖에 있는 키가 있으면 그쪽으로는 가지 못한다. 안으로 끌어들이지는 않는다.
            const Interval<double> own{math::Min(group.limit.min - key.time, 0.0),
                                       math::Max(group.limit.max - key.time, 0.0)};
            reach_ = any ? Interval<double>(math::Max(reach_.min, own.min),
                                            math::Min(reach_.max, own.max))
                         : own;
            any = true;
        }
    }
}

double CurveKeyDrag::LimitShift(double time) const noexcept {
    return limit_ ? reach_.Clamp(time) : time;
}

double CurveKeyDrag::LimitTime(const Group& group, double start, double time) const noexcept {
    return limit_ ? math::Clamp(time, math::Min(group.limit.min, start),
                                math::Max(group.limit.max, start))
                  : time;
}

Result<void> CurveKeyDrag::Move(usize index, double time, double value, const CurveSnap& snap,
                                EditChange change) noexcept {
    Group& group = groups_[index];
    const double shift = LimitShift(time);
    for (usize i = 0; i < group.start.Size(); ++i) {
        const CurveKeyMove& start = group.start[i];
        CurveKeyMove& last = group.last[i];
        // 스냅이 한계 밖의 눈금으로 보낼 수 있다.
        last.time = shift != 0 ? LimitTime(group, start.time,
                                           CurveSnap::Apply(start.time + shift, snap.time))
                               : start.time;
        last.value = value != 0 ? CurveSnap::Apply(start.value + value, snap.value) : start.value;
    }

    return Write(group, false, change);
}

Result<void> CurveKeyDrag::MoveTo(usize index, Optional<double> time, Optional<double> value,
                                  EditChange change) noexcept {
    Group& group = groups_[index];
    for (usize i = 0; i < group.start.Size(); ++i) {
        group.last[i].time =
            time ? LimitTime(group, group.start[i].time, *time) : group.start[i].time;
        group.last[i].value = value ? *value : group.start[i].value;
    }

    return Write(group, false, change);
}

bool CurveKeyDrag::HasMoved() const noexcept {
    for (const Group& group : groups_) {
        for (usize i = 0; i < group.start.Size(); ++i) {
            if (group.last[i].time != group.start[i].time ||
                group.last[i].value != group.start[i].value) {
                return true;
            }
        }
    }

    return false;
}

Result<void> CurveKeyDrag::Write(Group& group, bool restore, EditChange change) noexcept {
    const Array<CurveKeyMove>& places = restore ? group.start : group.last;
    if (places.IsEmpty()) {
        return Result<void>::Success();
    }

    auto written = group.source->MoveKeys(places.View(), change);
    if (written || written.Error() != ErrorCode::NotFound) {
        return written;
    }

    // 끄는 동안 밖에서 지운 키가 있다. 그것만 빼고 나머지를 옮긴다.
    Array<CurveKeyView> keys(allocator_);
    HashSet<uint32> alive(allocator_);
    if (auto read = group.source->ReadKeys(keys); !read) {
        return read;
    }

    for (const CurveKeyView& key : keys) {
        if (auto added = alive.Add(key.handle.value); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    const usize before = group.start.Size();
    for (usize i = before; i > 0; --i) {
        if (!alive.Contains(group.start[i - 1].handle.value)) {
            (void)group.start.TryRemoveAt(i - 1);
            (void)group.last.TryRemoveAt(i - 1);
        }
    }

    if (group.start.Size() != before) {
        // 없어진 키가 나머지를 막지 않게 한다. 이번 자리는 앞의 한계로 정한 것이라 그대로 쓴다.
        MeasureReach();
    }

    if (group.start.IsEmpty()) {
        return Result<void>::Success();
    }

    return group.start.Size() == before ? rocks::Move(written)
                                        : group.source->MoveKeys(places.View(), change);
}

Result<void> CurveKeyDrag::Finish() noexcept {
    for (Group& group : groups_) {
        if (auto moved = Write(group, false, EditChange::Final); !moved) {
            return moved;
        }
    }

    return Result<void>::Success();
}

Result<void> CurveKeyDrag::RemoveOverlapped() noexcept {
    for (const Group& group : groups_) {
        if (auto removed = RemoveOverlappedIn(group); !removed) {
            return removed;
        }
    }

    return Result<void>::Success();
}

Result<void> CurveKeyDrag::Cancel() noexcept {
    Result<void> result = Result<void>::Success();
    for (Group& group : groups_) {
        auto restored = Write(group, true, EditChange::Final);
        if (!restored && result) {
            result = rocks::Move(restored);
        }
    }

    return result;
}

void CurveKeyDrag::Clear() noexcept {
    groups_.Clear();
    reach_ = {0, 0};
}

void CurveKeyDrag::RemoveCurve(CurveId curve) noexcept {
    for (usize i = groups_.Size(); i > 0; --i) {
        if (groups_[i - 1].curve == curve) {
            (void)groups_.TryRemoveAt(i - 1);
        }
    }

    MeasureReach();
}

Result<void> CurveKeyDrag::RemoveOverlappedIn(const Group& group) noexcept {
    // 옮긴 키의 처음 시간이다.
    HashMap<uint32, double> moved(allocator_);
    Array<CurveKeyView> keys(allocator_);
    auto ready = moved.Reserve(group.last.Size());
    if (ready) {
        ready = group.source->ReadKeys(keys);
    }

    if (!ready) {
        return ready;
    }

    for (usize i = 0; i < group.last.Size(); ++i) {
        // 시간이 그대로면 이 끌기가 겹치게 한 것이 아니다.
        if (group.last[i].time == group.start[i].time) {
            continue;
        }

        if (auto added = moved.Insert(group.last[i].handle.value, group.start[i].time); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    Array<CurveKeyHandle> removed(allocator_);
    auto collected = VisitOverlappedKeys(
        keys.Size(), [&](usize i) noexcept { return keys[i].time; },
        [&](usize i) noexcept {
            const double* from = moved.Find(keys[i].handle.value);
            return from ? Optional<double>(*from) : Optional<double>();
        },
        [&](usize i) noexcept { return removed.TryPushBack(keys[i].handle); });
    return collected && !removed.IsEmpty() ? group.source->RemoveKeys(removed.View())
                                           : rocks::Move(collected);
}

} // namespace rocks::ui
