#include "BodyMoverIkSolver.h"
#include "FullBodyIkSolver.h"
#include "IkSettings.h"
#include "LimbIkSolver.h"
#include "PoleIkSolver.h"
#include "SetTransformIkSolver.h"
#include "StretchLimbIkSolver.h"

#include <Core/Move.h>
#include <IkRig/BodyMoverIkGoal.generated.h>
#include <IkRig/BodyMoverIkSettings.generated.h>
#include <IkRig/FullBodyIkBone.generated.h>
#include <IkRig/FullBodyIkGoal.generated.h>
#include <IkRig/FullBodyIkLimit.generated.h>
#include <IkRig/FullBodyIkRootPrePull.generated.h>
#include <IkRig/FullBodyIkSettings.generated.h>
#include <IkRig/StretchLimbIkBone.generated.h>
#include <IkRig/StretchLimbIkSettings.generated.h>
#include <Meta/GeneratedType.h>

namespace rocks::ik_detail {

namespace {

// 배열이 있어 그대로 복사할 수 없는 설정이다. 생성된 복사라 필드를 더해도 빠지지 않는다. 오류:
// OutOfMemory.
template <class Settings>
Result<void> CopyIkSettings(Settings& to, const Settings& from, Allocator& allocator) noexcept {
    return GeneratedType<Settings>::CopyValue(to, from, allocator);
}

Result<UniquePtr<IkSolver>> AsIkSolver(auto&& made) noexcept {
    return made ? Result<UniquePtr<IkSolver>>::Success(Move(made.Value()))
                : Result<UniquePtr<IkSolver>>::Failure(made.Error());
}

} // namespace

Result<UniquePtr<IkSolver>> MakeIkSolver(const LimbIkSettings& settings,
                                         Allocator& allocator) noexcept {
    return AsIkSolver(UniquePtr<LimbIkSolver>::TryMake(allocator, settings, allocator));
}

Result<UniquePtr<IkSolver>> MakeIkSolver(const StretchLimbIkSettings& settings,
                                         Allocator& allocator) noexcept {
    StretchLimbIkSettings copy(allocator);
    if (auto copied = CopyIkSettings(copy, settings, allocator); !copied) {
        return Result<UniquePtr<IkSolver>>::Failure(copied.Error());
    }

    return AsIkSolver(UniquePtr<StretchLimbIkSolver>::TryMake(allocator, Move(copy), allocator));
}

Result<UniquePtr<IkSolver>> MakeIkSolver(const PoleIkSettings& settings,
                                         Allocator& allocator) noexcept {
    return AsIkSolver(UniquePtr<PoleIkSolver>::TryMake(allocator, settings, allocator));
}

Result<UniquePtr<IkSolver>> MakeIkSolver(const BodyMoverIkSettings& settings,
                                         Allocator& allocator) noexcept {
    BodyMoverIkSettings copy(allocator);
    if (auto copied = CopyIkSettings(copy, settings, allocator); !copied) {
        return Result<UniquePtr<IkSolver>>::Failure(copied.Error());
    }

    return AsIkSolver(UniquePtr<BodyMoverIkSolver>::TryMake(allocator, Move(copy), allocator));
}

Result<UniquePtr<IkSolver>> MakeIkSolver(const SetTransformIkSettings& settings,
                                         Allocator& allocator) noexcept {
    return AsIkSolver(UniquePtr<SetTransformIkSolver>::TryMake(allocator, settings));
}

Result<UniquePtr<IkSolver>> MakeIkSolver(const FullBodyIkSettings& settings,
                                         Allocator& allocator) noexcept {
    FullBodyIkSettings copy(allocator);
    if (auto copied = CopyIkSettings(copy, settings, allocator); !copied) {
        return Result<UniquePtr<IkSolver>>::Failure(copied.Error());
    }

    return AsIkSolver(UniquePtr<FullBodyIkSolver>::TryMake(allocator, Move(copy), allocator));
}

} // namespace rocks::ik_detail
