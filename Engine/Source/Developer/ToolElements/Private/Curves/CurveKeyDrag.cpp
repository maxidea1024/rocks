#include "CurveKeyDrag.h"

#include "../Editing/OverlappedKeys.h"

#include <Core/Containers/HashMap.h>
#include <Core/Containers/HashSet.h>

namespace rocks::ui {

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

    return groups_.TryPushBack(rocks::Move(group));
}

Result<void> CurveKeyDrag::Move(usize index, double time, double value, const CurveSnap& snap,
                                EditChange change) noexcept {
    Group& group = groups_[index];
    for (usize i = 0; i < group.start.Size(); ++i) {
        const CurveKeyMove& start = group.start[i];
        CurveKeyMove& last = group.last[i];
        last.time = time != 0 ? CurveSnap::Apply(start.time + time, snap.time) : start.time;
        last.value = value != 0 ? CurveSnap::Apply(start.value + value, snap.value) : start.value;
    }

    return Write(group, false, change);
}

Result<void> CurveKeyDrag::MoveTo(usize index, Optional<double> time, Optional<double> value,
                                  EditChange change) noexcept {
    Group& group = groups_[index];
    for (usize i = 0; i < group.start.Size(); ++i) {
        group.last[i].time = time ? *time : group.start[i].time;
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
}

void CurveKeyDrag::RemoveCurve(CurveId curve) noexcept {
    for (usize i = groups_.Size(); i > 0; --i) {
        if (groups_[i - 1].curve == curve) {
            (void)groups_.TryRemoveAt(i - 1);
        }
    }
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
