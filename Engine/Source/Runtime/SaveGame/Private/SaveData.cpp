#include <SaveGame/SaveData.h>

namespace rocks {

namespace {

// 조각 하나의 상한이다. SavedWorldState::bytes의 MaxElements와 같다.
constexpr usize MaxWorldStatePartBytes = usize{1024} * 1024;

} // namespace

Result<void> SaveData::ListWorldStates(Array<Guid>& out) const noexcept {
    const usize before = out.Size();
    for (const SavedWorldState& part : worldStates_) {
        if (out.Contains(part.level)) {
            continue;
        }

        if (auto pushed = out.TryPushBack(part.level); !pushed) {
            (void)out.TryResize(before);
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> SaveData::ReadWorldState(const Guid& level, Array<uint8>& out) const noexcept {
    out.Clear();
    bool found = false;
    for (const SavedWorldState& part : worldStates_) {
        if (part.level != level) {
            continue;
        }

        found = true;
        if (auto appended = out.TryAppend(part.bytes.View()); !appended) {
            out.Clear();
            return appended;
        }
    }

    return found ? Result<void>::Success() : Result<void>::Failure(ErrorCode::NotFound);
}

Result<void> SaveData::SetWorldState(const Guid& level, Span<const uint8> bytes) noexcept {
    if (bytes.Size() == 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Allocator& allocator = worldStates_.GetAllocator();
    Array<SavedWorldState> parts(allocator);
    for (usize begin = 0; begin < bytes.Size(); begin += MaxWorldStatePartBytes) {
        const usize left = bytes.Size() - begin;
        SavedWorldState part(allocator);
        part.level = level;
        if (auto copied = part.bytes.TryAppend(
                Span<const uint8>(bytes.Data() + begin,
                                  left < MaxWorldStatePartBytes ? left : MaxWorldStatePartBytes));
            !copied) {
            return copied;
        }

        if (auto pushed = parts.TryPushBack(Move(part)); !pushed) {
            return pushed;
        }
    }

    // 자리를 먼저 잡는다. 그 뒤로는 실패하지 않으므로 옛 상태를 지워도 된다.
    if (auto reserved = worldStates_.TryEnsureCapacity(worldStates_.Size() + parts.Size());
        !reserved) {
        return reserved;
    }

    RemoveWorldState(level);
    for (SavedWorldState& part : parts) {
        if (auto pushed = worldStates_.TryPushBack(Move(part)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

bool SaveData::RemoveWorldState(const Guid& level) noexcept {
    bool removed = false;
    for (usize index = worldStates_.Size(); index > 0; --index) {
        if (worldStates_[index - 1].level == level) {
            removed = worldStates_.TryRemoveAt(index - 1).IsOk() || removed;
        }
    }

    return removed;
}

} // namespace rocks
