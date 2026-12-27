#include "BodyMoverIkSolver.h"
#include "FullBodyIkSolver.h"
#include "IkSettings.h"
#include "LimbIkSolver.h"
#include "PoleIkSolver.h"
#include "SetTransformIkSolver.h"
#include "StretchLimbIkSolver.h"

#include <Core/Math/MathUtility.h>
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

bool IsFiniteLimit(const FullBodyIkLimit& limit) noexcept {
    return math::IsFinite(limit.minimum) && math::IsFinite(limit.maximum);
}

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

bool IsFiniteSetting(const LimbIkSettings& settings) noexcept {
    const LimbIkOptions& options = settings.options;
    return math::IsFinite(options.reachPrecision) && math::IsFinite(options.minRotationAngle) &&
           math::IsFinite(options.pullDistribution) && math::IsFinite(options.reachStepAlpha);
}

bool IsFiniteSetting(const StretchLimbIkSettings& settings) noexcept {
    return math::IsFinite(settings.maxStretchDistance) &&
           math::IsFinite(settings.stretchStartPercent) &&
           math::IsFinite(settings.endRotationAlpha) && math::IsFinite(settings.squashStrength);
}

bool IsFiniteSetting(const PoleIkSettings& settings) noexcept {
    return math::IsFinite(settings.alpha);
}

bool IsFiniteSetting(const BodyMoverIkSettings& settings) noexcept {
    return math::IsFinite(settings.positionAlpha) && math::IsFinite(settings.rotationAlpha) &&
           settings.positionPositive.IsFinite() && settings.positionNegative.IsFinite() &&
           settings.rotationAxisAlpha.IsFinite();
}

bool IsFiniteSetting(const SetTransformIkSettings& settings) noexcept {
    return math::IsFinite(settings.positionAlpha) && math::IsFinite(settings.rotationAlpha) &&
           math::IsFinite(settings.alpha);
}

bool IsFiniteSetting(const FullBodyIkSettings& settings) noexcept {
    const FullBodyIkRootPrePull& pull = settings.rootPrePull;
    return math::IsFinite(settings.massMultiplier) && math::IsFinite(settings.pullChainAlpha) &&
           math::IsFinite(settings.maxAngle) && math::IsFinite(settings.overRelaxation) &&
           math::IsFinite(pull.positionAlpha) && math::IsFinite(pull.rotationAlpha) &&
           pull.positionAxisAlpha.IsFinite() && pull.rotationAxisAlpha.IsFinite();
}

bool IsFiniteSetting(const FullBodyIkGoal& goal) noexcept {
    return math::IsFinite(goal.strengthAlpha) && math::IsFinite(goal.pullChainAlpha) &&
           math::IsFinite(goal.pinRotation);
}

bool IsFiniteSetting(const FullBodyIkBone& bone) noexcept {
    return math::IsFinite(bone.rotationStiffness) && math::IsFinite(bone.positionStiffness) &&
           IsFiniteLimit(bone.limitX) && IsFiniteLimit(bone.limitY) && IsFiniteLimit(bone.limitZ) &&
           bone.preferredAngles.IsFinite();
}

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
