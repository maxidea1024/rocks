#include "PelvisRetargetStep.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <IkRig/IkMath.h>

namespace rocks {

namespace {

// 골반이 이보다 낮으면 키 비율을 구할 수 없다(cm).
constexpr double MinimumPelvisHeight = 1.0e-4;
// 원본의 가랑이가 이보다 낮으면 이 높이로 본다(cm).
constexpr double MinimumCrotchHeight = 1.0;
constexpr float MinimumFalloffPercent = 0.1f;

bool IsFinitePelvisSetting(const PelvisRetargetSettings& settings) noexcept {
    for (const float value :
         {settings.rotationAlpha, settings.translationAlpha, settings.scaleHorizontal,
          settings.scaleVertical, settings.blendToSource, settings.floorConstraintWeight,
          settings.sourceCrotchOffset, settings.targetCrotchOffset, settings.groundFalloffPercent,
          settings.affectIkHorizontal, settings.affectIkVertical}) {
        if (!math::IsFinite(value)) {
            return false;
        }
    }

    return settings.blendToAbsolute.IsFinite() && settings.localOffset.IsFinite() &&
           settings.globalOffset.IsFinite() && settings.blendToSourceWeights.IsFinite();
}

Vec3 ClampToUnit(const Vec3& value) noexcept {
    return Vec3(math::Clamp(value.x, 0.0f, 1.0f), math::Clamp(value.y, 0.0f, 1.0f),
                math::Clamp(value.z, 0.0f, 1.0f));
}

Vec3d ScaleOf(const PelvisRetargetSettings& settings) noexcept {
    const double horizontal = static_cast<double>(settings.scaleHorizontal);
    return Vec3d(horizontal, horizontal, static_cast<double>(settings.scaleVertical));
}

// 축마다 다른 정도로 섞는다.
Vec3d LerpAxes(const Vec3d& from, const Vec3d& to, const Vec3d& alpha) noexcept {
    return from + (to - from) * alpha;
}

} // namespace

Result<UniquePtr<RetargetStep>>
PelvisRetargetStep::CloneUnbound(Allocator& allocator) const noexcept {
    using Made = Result<UniquePtr<RetargetStep>>;
    auto made = UniquePtr<PelvisRetargetStep>::TryMake(allocator, settings_);
    return made ? Made::Success(Move(made.Value())) : Made::Failure(made.Error());
}

Result<bool> PelvisRetargetStep::Bind(RetargetBindContext& context) noexcept {
    auto localOffset = settings_.localRotationOffset.TryNormalize();
    auto globalOffset = settings_.globalRotationOffset.TryNormalize();
    if (!IsFinitePelvisSetting(settings_) || !localOffset || !globalOffset) {
        context.Report(RetargetBindIssue::Kind::InvalidSetting);
        return Result<bool>::Success(false);
    }

    settings_.localRotationOffset = localOffset.Value();
    settings_.globalRotationOffset = globalOffset.Value();
    for (float* const value : {&settings_.rotationAlpha, &settings_.translationAlpha,
                               &settings_.blendToSource, &settings_.floorConstraintWeight,
                               &settings_.affectIkHorizontal, &settings_.affectIkVertical}) {
        *value = math::Clamp(*value, 0.0f, 1.0f);
    }

    settings_.blendToSourceWeights = ClampToUnit(settings_.blendToSourceWeights);
    settings_.blendToAbsolute = Vec3(math::Max(settings_.blendToAbsolute.x, 0.0f),
                                     math::Max(settings_.blendToAbsolute.y, 0.0f),
                                     math::Max(settings_.blendToAbsolute.z, 0.0f));
    settings_.groundFalloffPercent =
        math::Clamp(settings_.groundFalloffPercent, MinimumFalloffPercent, 1.0f);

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

Quatd PelvisRetargetStep::MakeRotation(const Quatd& source) const noexcept {
    const Quatd moved = source * source_.rotation.Conjugate() * target_.rotation;
    return ik_math::BlendRotation(
        target_.rotation, settings_.globalRotationOffset * moved * settings_.localRotationOffset,
        static_cast<double>(settings_.rotationAlpha));
}

double PelvisRetargetStep::ConstrainHeight(double sourceHeight, double height) const noexcept {
    // 서 있는 높이보다 높으면 맞출 바닥이 없다.
    if (settings_.floorConstraintWeight <= 0.0f || sourceHeight > source_.position.z) {
        return height;
    }

    const double sourceCrotch = static_cast<double>(settings_.sourceCrotchOffset);
    const double targetCrotch = static_cast<double>(settings_.targetCrotchOffset);
    const double percent = (sourceHeight - sourceCrotch) /
                           math::Max(MinimumCrotchHeight, source_.position.z - sourceCrotch);
    const double wanted = (target_.position.z - targetCrotch) * percent + targetCrotch;
    double weight = static_cast<double>(settings_.floorConstraintWeight);
    const double falloffHeight =
        target_.position.z * static_cast<double>(settings_.groundFalloffPercent);
    if (settings_.usesGroundFalloff && falloffHeight > MinimumPelvisHeight) {
        weight *= 1.0 - math::Clamp(height, 0.0, falloffHeight) / falloffHeight;
    }

    return height + (wanted - height) * weight;
}

Vec3d PelvisRetargetStep::MovePosition(const Vec3d& source) const noexcept {
    const Vec3d absolute = target_.position + (source - source_.position);
    // 비율을 구하지 못하면 움직인 거리만 옮긴다. 자리를 옮기면 골반의 높이만큼 묻히거나 뜬다.
    const Vec3d scaled = hasHeightRatio_ ? source * heightRatio_ : absolute;
    Vec3d position = LerpAxes(scaled, absolute, Vec3d(settings_.blendToAbsolute));
    position.z = ConstrainHeight(source.z, position.z);
    return position;
}

bool PelvisRetargetStep::Run(RetargetFrame& frame, RetargetStepWork&) const noexcept {
    const Vec3d scale = ScaleOf(settings_);
    const Transform3d& source = frame.source[source_.index];
    const Quatd rotation = MakeRotation(source.rotation);
    const Vec3d moved = MovePosition(source.translation);

    const double toSource = static_cast<double>(settings_.blendToSource);
    Vec3d position =
        LerpAxes(moved, source.translation, Vec3d(settings_.blendToSourceWeights) * toSource);
    position.z *= scale.z;
    position.x = target_.position.x + (position.x - target_.position.x) * scale.x;
    position.y = target_.position.y + (position.y - target_.position.y) * scale.y;
    position += Vec3d(settings_.globalOffset);
    position += rotation.RotateVector(Vec3d(settings_.localOffset));
    position = Lerp(target_.position, position, static_cast<double>(settings_.translationAlpha));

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
    const double followHorizontal = static_cast<double>(settings_.affectIkHorizontal);
    frame.pelvis.ikFollow =
        Vec3d(followHorizontal, followHorizontal, static_cast<double>(settings_.affectIkVertical));
    return true;
}

} // namespace rocks
