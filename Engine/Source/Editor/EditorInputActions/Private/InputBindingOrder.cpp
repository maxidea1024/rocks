#include "InputBindingOrder.h"

#include "InputBindingGroups.h"

#include <Core/Move.h>

namespace rocks::editor {

namespace {

// from 묶음을 뽑은 뒤의 순서에서 target 묶음의 위나 아래 자리다.
usize InsertPosition(usize from, usize target, InputDropSide side) noexcept {
    const usize position = side == InputDropSide::Above ? target : target + 1;
    return from < position ? position - 1 : position;
}

} // namespace

Result<bool> TryMoveInputBinding(Array<input::InputBinding>& bindings, usize from, usize target,
                                 InputDropSide side) noexcept {
    if (from >= bindings.Size() || target >= bindings.Size() ||
        bindings[from].action != bindings[target].action) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    if (from == target) {
        return Result<bool>::Success(false);
    }

    // 끌어온 쪽에서 본 끝자리다. 대상을 넘지 않는 쪽에 놓으면 대상 바로 앞의 같은 액션 자리다.
    const bool forward = from < target;
    const bool passesTarget = side == (forward ? InputDropSide::Below : InputDropSide::Above);
    const Guid action = bindings[from].action;
    usize place = from;
    for (usize index = from; index != target;) {
        index = forward ? index + 1 : index - 1;
        if (bindings[index].action != action || (index == target && !passesTarget)) {
            continue;
        }

        input::InputBinding moved = Move(bindings[place]);
        bindings[place] = Move(bindings[index]);
        bindings[index] = Move(moved);
        place = index;
    }

    return Result<bool>::Success(place != from);
}

Result<bool> TryMoveInputBindingGroup(Array<input::InputBinding>& bindings, const Guid& moved,
                                      const Guid& target, InputDropSide side) noexcept {
    InputBindingGroups groups(bindings.GetAllocator());
    if (auto built = groups.TryBuild(bindings.View()); !built) {
        return Result<bool>::Failure(built.Error());
    }

    const usize from = groups.Find(moved);
    const usize to = groups.Find(target);
    if (from >= groups.Count() || to >= groups.Count()) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    const usize position = InsertPosition(from, to, side);
    if (position == from || from == to) {
        return Result<bool>::Success(false);
    }

    Array<input::InputBinding> arranged(bindings.GetAllocator());
    if (auto reserved = arranged.TryReserve(bindings.Size()); !reserved) {
        return Result<bool>::Failure(reserved.Error());
    }

    // 자리를 다 확보했으므로 옮기기는 실패하지 않는다.
    const auto append = [&](usize group) noexcept {
        for (const uint32 index : groups.Bindings(group)) {
            (void)arranged.TryPushBack(Move(bindings[index]));
        }
    };
    usize next = 0;
    for (usize place = 0; place < groups.Count(); ++place) {
        if (place == position) {
            append(from);
            continue;
        }

        if (next == from) {
            ++next;
        }

        append(next);
        ++next;
    }

    bindings = Move(arranged);
    return Result<bool>::Success(true);
}

} // namespace rocks::editor
