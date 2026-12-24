#include <Core/Math/MathUtility.h>
#include <Platform/Fatal.h>
#include <RenderData/RenderIds.h>
#include <Renderer/RenderProfileRows.h>

namespace rocks::render {

RenderProfileRows::RenderProfileRows(Allocator& allocator, uint32 maxRows) noexcept
    : maxRows_(maxRows), generations_(allocator), alive_(allocator), users_(allocator),
      rowOf_(allocator), used_(allocator), changed_(allocator) {
}

Result<void> RenderProfileRows::EnsureDefaultRow() noexcept {
    if (!used_.IsEmpty()) {
        return Result<void>::Success();
    }

    if (auto reserved = changed_.TryEnsureCapacity(changed_.Size() + 1); !reserved) {
        return reserved;
    }

    if (auto pushed = used_.TryPushBack(true); !pushed) {
        return pushed;
    }

    MarkChanged(DefaultProfileRow);
    return Result<void>::Success();
}

usize RenderProfileRows::IdCountFor(usize count, SlotHandle id) noexcept {
    return !id.IsNull() && id.index < RenderIdIndexLimit && id.index >= count
               ? static_cast<usize>(id.index) + 1
               : count;
}

Result<void> RenderProfileRows::Reserve(usize idCount, usize adds) noexcept {
    const usize ids = math::Max(idCount, alive_.Size());
    if (auto reserved = generations_.TryEnsureCapacity(ids); !reserved) {
        return reserved;
    }

    if (auto reserved = alive_.TryEnsureCapacity(ids); !reserved) {
        return reserved;
    }

    if (auto reserved = users_.TryEnsureCapacity(ids); !reserved) {
        return reserved;
    }

    if (auto reserved = rowOf_.TryEnsureCapacity(ids); !reserved) {
        return reserved;
    }

    // 행은 상한까지만 늘고 바뀐 행은 행마다 한 번이다.
    const usize rows = math::Min(used_.Size() + adds, static_cast<usize>(maxRows_));
    if (auto reserved = used_.TryEnsureCapacity(rows); !reserved) {
        return reserved;
    }

    if (auto reserved = changed_.TryEnsureCapacity(rows); !reserved) {
        return reserved;
    }

    while (alive_.Size() < ids) {
        (void)generations_.TryPushBack(0);
        (void)alive_.TryPushBack(false);
        (void)users_.TryPushBack(0);
        (void)rowOf_.TryPushBack(maxRows_);
    }

    return Result<void>::Success();
}

Result<uint32> RenderProfileRows::Add(SlotHandle id) noexcept {
    if (id.IsNull() || id.index >= RenderIdIndexLimit) {
        return Result<uint32>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto reserved = Reserve(IdCountFor(0, id), 1); !reserved) {
        return Result<uint32>::Failure(reserved.Error());
    }

    if (alive_[id.index]) {
        return Result<uint32>::Failure(ErrorCode::AlreadyExists);
    }

    if (id.generation <= generations_[id.index]) {
        return Result<uint32>::Failure(ErrorCode::StaleHandle);
    }

    const uint32 row = FreeRow();
    if (row == maxRows_) {
        return Result<uint32>::Failure(ErrorCode::CapacityExceeded);
    }

    if (row == used_.Size()) {
        if (auto pushed = used_.TryPushBack(false); !pushed) {
            return Result<uint32>::Failure(pushed.Error());
        }
    }

    used_[row] = true;
    generations_[id.index] = id.generation;
    alive_[id.index] = true;
    users_[id.index] = 0;
    rowOf_[id.index] = row;
    ++liveCount_;
    MarkChanged(row);
    return Result<uint32>::Success(row);
}

Result<uint32> RenderProfileRows::Remove(SlotHandle id) noexcept {
    if (!IsLive(id)) {
        return Result<uint32>::Failure(ErrorCode::StaleHandle);
    }

    if (users_[id.index] != 0) {
        return Result<uint32>::Failure(ErrorCode::Busy);
    }

    const uint32 row = rowOf_[id.index];
    used_[row] = false;
    alive_[id.index] = false;
    rowOf_[id.index] = maxRows_;
    --liveCount_;
    MarkChanged(row);
    return Result<uint32>::Success(row);
}

bool RenderProfileRows::IsLive(SlotHandle id) const noexcept {
    return !id.IsNull() && id.index < alive_.Size() && alive_[id.index] &&
           generations_[id.index] == id.generation;
}

uint32 RenderProfileRows::RowOf(SlotHandle id) const noexcept {
    if (!IsLive(id)) {
        platform::Fatal("RenderProfileRows::RowOf on a profile that is not live");
    }

    return rowOf_[id.index];
}

void RenderProfileRows::AddUser(SlotHandle id) noexcept {
    if (!IsLive(id)) {
        platform::Fatal("RenderProfileRows::AddUser on a profile that is not live");
    }

    ++users_[id.index];
}

void RenderProfileRows::RemoveUser(SlotHandle id) noexcept {
    if (!IsLive(id) || users_[id.index] == 0) {
        platform::Fatal("RenderProfileRows::RemoveUser without a matching AddUser");
    }

    --users_[id.index];
}

uint32 RenderProfileRows::UserCount(SlotHandle id) const noexcept {
    return IsLive(id) ? users_[id.index] : 0;
}

void RenderProfileRows::MarkChanged(uint32 row) noexcept {
    for (const uint32 changed : changed_) {
        if (changed == row) {
            return;
        }
    }

    (void)changed_.TryPushBack(row);
}

uint32 RenderProfileRows::FreeRow() const noexcept {
    for (uint32 row = DefaultProfileRow + 1; row < used_.Size(); ++row) {
        if (!used_[row]) {
            return row;
        }
    }

    return used_.Size() < maxRows_ ? static_cast<uint32>(used_.Size()) : maxRows_;
}

} // namespace rocks::render
