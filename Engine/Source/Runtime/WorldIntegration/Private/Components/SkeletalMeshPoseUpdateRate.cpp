#include "PoseUpdateRate.h"

#include "../PoseUpdateRateSettings.h"

#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Debug/DebugDraw.h>
#include <World/World.h>
#include <World/Component.generated.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <WorldIntegration/Components/AnimationMode.generated.h>
#include <WorldIntegration/Components/KinematicBonesUpdateToPhysics.generated.h>
#include <WorldIntegration/Components/MeshComponent.generated.h>
#include <WorldIntegration/Components/PhysicsTransformUpdateMode.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkinCacheUsage.generated.h>
#include <WorldIntegration/Components/SkinnedMeshComponent.generated.h>
#include <WorldIntegration/Components/VisibilityBasedPoseTick.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>

#include "SkeletalMeshShownPose.h"

// 화면 크기로 정하는 pose 계산의 간격이다(Docs/Design/AnimationBudget 6장, UE URO).
namespace rocks {

namespace {

#if ROCKS_DEBUG_DRAWING
// UE FAnimUpdateRateParameters::GetUpdateRateDebugColor다.
Color PoseUpdateRateColor(int32 interval) noexcept {
    switch (interval) {
    case 1:
        return Color::Red();
    case 2:
        return Color::Green();
    case 3:
        return Color::Blue();
    default:
        return Color::Black();
    }
}
#endif

} // namespace

Result<void> SkeletalMeshComponent::SetPoseUpdateRateParameters(
    const PoseUpdateRateParameters& parameters) noexcept {
    if (!parameters.IsValid()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!poseUpdateRate_) {
        auto made = UniquePtr<PoseUpdateRate>::TryMake(clipLocal_.GetAllocator());
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        poseUpdateRate_ = Move(made.Value());
    }

    poseUpdateRate_->parameters = parameters;
    return Result<void>::Success();
}

bool SkeletalMeshComponent::UsesPoseUpdateRate() const noexcept {
    return EnablesUpdateRateOptimizations() && LeaderPoseComponent().IsNull() && HasWorld() &&
           pose_update_rate_settings::IsEnabled();
}

PoseUpdateStep SkeletalMeshComponent::AdvancePoseUpdateRate(double deltaSeconds) noexcept {
    // 메모리가 없으면 매 Tick 계산하고 다음에 다시 만든다.
    if (!poseUpdateRate_ && !SetPoseUpdateRateParameters(PoseUpdateRateParameters{})) {
        return {};
    }

    const RenderedView rendered = TakeRenderedView();
    PoseUpdateRate::View view;
    view.isDrawn = rendered.isDrawn;
    view.isMeasured = rendered.isMeasured;
    view.isSeen = rendered.isSeen;
    view.screenSize = rendered.screenSize;
    view.isPlayerControlled = IsOwnedByPlayer();
    view.lod = rendered.lod;

    PoseUpdateRate::Overrides overrides;
    overrides.interpolates = pose_update_rate_settings::Interpolates();
    overrides.forcesInterpolation = pose_update_rate_settings::ForcesInterpolation();
    overrides.forcedInterval = pose_update_rate_settings::ForcedInterval();
    // 같은 Actor의 메시는 간격이 같으면 같은 Tick에 계산한다.
    return poseUpdateRate_->Advance(deltaSeconds, view, GetOwner().slot, overrides);
}

bool SkeletalMeshComponent::IsOwnedByPlayer() noexcept {
    ObjectHandle instigator;
    const auto isControlled = [&instigator](Actor& actor) noexcept {
        instigator = actor.Instigator();
        return actor.HasPlayerController();
    };
    auto owner = GetWorld().With<Actor>(GetOwner(), isControlled);
    if (!owner || owner.Value() || instigator.IsNull()) {
        return owner && owner.Value();
    }

    auto maker = GetWorld().With<Actor>(instigator, isControlled);
    return maker && maker.Value();
}

void SkeletalMeshComponent::DrawPoseUpdateRate() noexcept {
#if ROCKS_DEBUG_DRAWING
    if (!isPoseStepFromRate_ || !poseUpdateRate_ ||
        !(DisplaysDebugUpdateRateOptimizations() || pose_update_rate_settings::Draws())) {
        return;
    }

    constexpr usize TextBytes = 64;
    char buffer[TextBytes];
    FixedStringBuilder text(buffer);
    (void)text.AppendFormat("1/{}", poseUpdateRate_->Interval());
    if (poseUpdateRate_->Interpolates()) {
        (void)text.Append(" I");
    }

    (void)text.AppendFormat(" {:.2f}", poseUpdateRate_->ScreenSize());
    const Color color = PoseUpdateRateColor(poseUpdateRate_->Interval());
    const ComponentBounds& bounds = Bounds();
    DrawDebugBox(GetWorld(), bounds.origin, bounds.boxExtent, color);
    DebugTextOptions options;
    options.color = color;
    options.duration = 0.0f;
    DrawDebugString(GetWorld(), bounds.origin + Vec3d(0.0, 0.0, bounds.boxExtent.z), text.View(),
                    options);
#endif
}

} // namespace rocks
