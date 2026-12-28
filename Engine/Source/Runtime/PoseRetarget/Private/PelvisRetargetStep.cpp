#include "GoalSettingValues.h"
#include "PelvisRetargetStep.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <IkRig/IkMath.h>
#include <PoseRetarget/PelvisRetargetSettings.generated.h>
#include <PoseRetarget/RetargetDrivenCopy.h>

namespace rocks {

namespace {

// 골반이 이보다 낮으면 키 비율을 구할 수 없다(cm).
constexpr double MinimumPelvisHeight = 1.0e-4;
// 원본의 가랑이가 이보다 낮으면 이 높이로 본다(cm).
constexpr double MinimumCrotchHeight = 1.0;
constexpr float MinimumFalloffPercent = 0.1f;

using PelvisDriven = RetargetDrivenCopy<PelvisRetargetSettings>;

bool PreparePelvis(PelvisRetargetSettings& settings) noexcept {
    for (const float value :
         {settings.scaleHorizontal, settings.scaleVertical, settings.sourceCrotchOffset,
          settings.targetCrotchOffset, settings.groundFalloffPercent}) {
        if (!math::IsFinite(value)) {
            return false;
        }
    }

    settings.groundFalloffPercent =
        math::Clamp(settings.groundFalloffPercent, MinimumFalloffPercent, 1.0f);
    return goal_settings::ClampAlphas(
               {&settings.rotationAlpha, &settings.translationAlpha, &settings.blendToSource,
                &settings.floorConstraintWeight, &settings.affectIkHorizontal,
                &settings.affectIkVertical, &settings.blendToSourceWeights.x,
                &settings.blendToSourceWeights.y, &settings.blendToSourceWeights.z}) &&
           goal_settings::ClampToFloor({&settings.blendToAbsolute.x, &settings.blendToAbsolute.y,
                                        &settings.blendToAbsolute.z},
                                       0.0f) &&
           goal_settings::Normalize(settings.localRotationOffset) &&
           goal_settings::Normalize(settings.globalRotationOffset) &&
           settings.localOffset.IsFinite() && settings.globalOffset.IsFinite();
}

Vec3d ScaleOf(const PelvisRetargetSettings& settings) noexcept {
    const double horizontal = static_cast<double>(settings.scaleHorizontal);
    return Vec3d(horizontal, horizontal, static_cast<double>(settings.scaleVertical));
}

} // namespace

Result<UniquePtr<RetargetStep>>
PelvisRetargetStep::CloneUnbound(Allocator& allocator) const noexcept {
    using Made = Result<UniquePtr<RetargetStep>>;
    auto made = UniquePtr<PelvisRetargetStep>::TryMake(allocator, settings_);
    return made ? Made::Success(Move(made.Value())) : Made::Failure(made.Error());
}

Result<bool> PelvisRetargetStep::Bind(RetargetBindContext& context) noexcept {
    if (!PreparePelvis(settings_)) {
        context.Report(RetargetBindIssue::Kind::InvalidSetting);
        return Result<bool>::Success(false);
    }

    const struct {
        const RetargetSkeleton& skeleton;
        Name bone;
        RetargetSide side;
        Bone& out;
    } ends[] = {
        {context.Source(), settings_.sourceBone, RetargetSide::Source, source_},
        {context.Target(), settings_.targetBone, RetargetSide::Target, target_},
    };
    bool isFound = true;
    for (const auto& end : ends) {
        const Name name = end.bone != Name{} ? end.bone : end.skeleton.PelvisBone();
        const int32 bone = context.FindBone(name, end.side);
        if (bone < 0) {
            isFound = false;
            continue;
        }

        const Transform3d& reference = end.skeleton.PoseComponent(static_cast<uint32>(bone));
        end.out = {static_cast<uint32>(bone), reference.translation, reference.rotation};
    }

    if (!isFound) {
        return Result<bool>::Success(false);
    }

    hasHeightRatio_ = true;
    for (const auto& end : ends) {
        if (end.out.position.z <= MinimumPelvisHeight) {
            hasHeightRatio_ = false;
            context.Report(RetargetBindIssue::Kind::PelvisOnFloor,
                           end.skeleton.Hierarchy().BoneName(end.out.index), end.side);
        }
    }

    heightRatio_ = hasHeightRatio_ ? target_.position.z / source_.position.z : 1.0;
    context.SetPelvisScale(ScaleOf(settings_) * heightRatio_);
    context.SetPlacedPelvis(target_.index);
    return Result<bool>::Success(true);
}

Result<UniquePtr<RetargetDrivenSettings>>
PelvisRetargetStep::CreateDrivenSettings(Allocator& allocator) const noexcept {
    return PelvisDriven::Make(settings_, PreparePelvis, allocator);
}

Quatd PelvisRetargetStep::MakeRotation(const PelvisRetargetSettings& settings,
                                       const Quatd& source) const noexcept {
    const Quatd moved = source * source_.rotation.Conjugate() * target_.rotation;
    return ik_math::BlendRotation(
        target_.rotation, settings.globalRotationOffset * moved * settings.localRotationOffset,
        static_cast<double>(settings.rotationAlpha));
}

double PelvisRetargetStep::ConstrainHeight(const PelvisRetargetSettings& settings,
                                           double sourceHeight, double height) const noexcept {
    // 서 있는 높이보다 높으면 맞출 바닥이 없다.
    if (settings.floorConstraintWeight <= 0.0f || sourceHeight > source_.position.z) {
        return height;
    }

    const double sourceCrotch = static_cast<double>(settings.sourceCrotchOffset);
    const double targetCrotch = static_cast<double>(settings.targetCrotchOffset);
    const double percent = (sourceHeight - sourceCrotch) /
                           math::Max(MinimumCrotchHeight, source_.position.z - sourceCrotch);
    const double wanted = (target_.position.z - targetCrotch) * percent + targetCrotch;
    double weight = static_cast<double>(settings.floorConstraintWeight);
    const double falloffHeight =
        target_.position.z * static_cast<double>(settings.groundFalloffPercent);
    if (settings.usesGroundFalloff && falloffHeight > MinimumPelvisHeight) {
        weight *= 1.0 - math::Clamp(height, 0.0, falloffHeight) / falloffHeight;
    }

    return height + (wanted - height) * weight;
}

Vec3d PelvisRetargetStep::MovePosition(const PelvisRetargetSettings& settings,
                                       const Vec3d& source) const noexcept {
    const Vec3d absolute = target_.position + (source - source_.position);
    // 비율을 구하지 못하면 움직인 거리만 옮긴다. 자리를 옮기면 골반의 높이만큼 묻히거나 뜬다.
    const Vec3d scaled = hasHeightRatio_ ? source * heightRatio_ : absolute;
    Vec3d position = goal_settings::LerpAxes(scaled, absolute, Vec3d(settings.blendToAbsolute));
    position.z = ConstrainHeight(settings, source.z, position.z);
    return position;
}

bool PelvisRetargetStep::Run(RetargetFrame& frame, RetargetStepWork& work) const noexcept {
    const PelvisRetargetSettings& settings = PelvisDriven::StepOf(work, settings_);
    const Vec3d scale = ScaleOf(settings);
    const Transform3d& source = frame.source[source_.index];
    const Quatd rotation = MakeRotation(settings, source.rotation);
    const Vec3d moved = MovePosition(settings, source.translation);

    const double toSource = static_cast<double>(settings.blendToSource);
    Vec3d position = goal_settings::LerpAxes(moved, source.translation,
                                             Vec3d(settings.blendToSourceWeights) * toSource);
    position.z *= scale.z;
    position.x = target_.position.x + (position.x - target_.position.x) * scale.x;
    position.y = target_.position.y + (position.y - target_.position.y) * scale.y;
    position += Vec3d(settings.globalOffset);
    position += rotation.RotateVector(Vec3d(settings.localOffset));
    position = Lerp(target_.position, position, static_cast<double>(settings.translationAlpha));

    if (frame.target.IsEvaluated(target_.index)) {
        Transform3d component = frame.target.Component(target_.index);
        component.rotation = rotation;
        component.translation = position;
        // 골반을 옮기지 못했으면 뒤의 step이 볼 거리도 없다.
        if (!frame.target.MoveBone(target_.index, component)) {
            return false;
        }
    }

    frame.pelvis.correction = position - moved;
    const double followHorizontal = static_cast<double>(settings.affectIkHorizontal);
    frame.pelvis.ikFollow =
        Vec3d(followHorizontal, followHorizontal, static_cast<double>(settings.affectIkVertical));
    return true;
}

} // namespace rocks
