#include "ChainMoveWork.h"

#include <Core/Move.h>

namespace rocks {

Result<UniquePtr<RetargetStepWork>> ChainMoveWork::Make(usize count,
                                                        Allocator& allocator) noexcept {
    using Made = Result<UniquePtr<RetargetStepWork>>;
    auto made = UniquePtr<ChainMoveWork>::TryMake(allocator, allocator);
    if (!made) {
        return Made::Failure(made.Error());
    }

    if (auto sized = made.Value()->positions.TryResize(count); !sized) {
        return Made::Failure(sized.Error());
    }

    if (auto sized = made.Value()->rotations.TryResize(count); !sized) {
        return Made::Failure(sized.Error());
    }

    return Made::Success(Move(made.Value()));
}

} // namespace rocks
