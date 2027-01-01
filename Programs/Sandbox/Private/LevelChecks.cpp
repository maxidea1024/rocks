#include "LevelChecks.h"

#include "PlumeSpritesLevelCheck.h"

#include <Core/Error.h>
#include <Core/Move.h>

namespace sandbox {

using namespace rocks;

Result<UniquePtr<LevelCheck>> CreateLevelCheck(Allocator& allocator, SandboxLevelCheck check,
                                               const char* capturePath) noexcept {
    switch (check) {
    case SandboxLevelCheck::PlumeSprites: {
        auto made = UniquePtr<PlumeSpritesLevelCheck>::TryMake(allocator, allocator, capturePath);
        if (!made) {
            return Result<UniquePtr<LevelCheck>>::Failure(made.Error());
        }

        UniquePtr<LevelCheck> levelCheck = Move(made.Value());
        return Result<UniquePtr<LevelCheck>>::Success(Move(levelCheck));
    }
    case SandboxLevelCheck::None:
        break;
    }

    return Result<UniquePtr<LevelCheck>>::Failure(ErrorCode::InvalidArgument);
}

} // namespace sandbox
