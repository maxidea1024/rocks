#include "CurveKeyDrag.h"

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
                                CurveChange change) noexcept {
    Group& group = groups_[index];
    for (usize i = 0; i < group.start.Size(); ++i) {
        const CurveKeyMove& start = group.start[i];
        CurveKeyMove& last = group.last[i];
        last.time = time != 0 ? CurveSnap::Apply(start.time + time, snap.time) : start.time;
        last.value = value != 0 ? CurveSnap::Apply(start.value + value, snap.value) : start.value;
    }

    return group.source->MoveKeys(group.last.View(), change);
}

Result<void> CurveKeyDrag::MoveTo(usize index, Optional<double> time, Optional<double> value,
                                  CurveChange change) noexcept {
    Group& group = groups_[index];
    for (usize i = 0; i < group.start.Size(); ++i) {
        group.last[i].time = time ? *time : group.start[i].time;
        group.last[i].value = value ? *value : group.start[i].value;
    }

    return group.source->MoveKeys(group.last.View(), change);
}

Result<void> CurveKeyDrag::Finish() noexcept {
    for (const Group& group : groups_) {
        if (auto moved = group.source->MoveKeys(group.last.View(), CurveChange::Final); !moved) {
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
    for (const Group& group : groups_) {
        auto restored = group.source->MoveKeys(group.start.View(), CurveChange::Final);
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
    HashSet<uint32> moved(allocator_);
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

        if (auto added = moved.Add(group.last[i].handle.value); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    // 시간이 이어서 겹친 키 묶음마다 옮긴 키 가운데 마지막 하나만 남긴다. 옮긴 키가 없는 묶음은
    // 건드리지 않는다.
    Array<CurveKeyHandle> removed(allocator_);
    for (usize begin = 0; begin < keys.Size();) {
        usize end = begin + 1;
        usize kept = moved.Contains(keys[begin].handle.value) ? begin : keys.Size();
        while (end < keys.Size() && keys[end].time - keys[end - 1].time <= CurveKeyOverlapTime) {
            kept = moved.Contains(keys[end].handle.value) ? end : kept;
            ++end;
        }

        for (usize i = begin; kept != keys.Size() && i < end; ++i) {
            if (i == kept) {
                continue;
            }

            if (auto added = removed.TryPushBack(keys[i].handle); !added) {
                return added;
            }
        }

        begin = end;
    }

    return removed.IsEmpty() ? Result<void>::Success() : group.source->RemoveKeys(removed.View());
}

} // namespace rocks::ui
