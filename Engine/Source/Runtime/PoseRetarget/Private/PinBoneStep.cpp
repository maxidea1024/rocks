#include "GoalSettingValues.h"
#include "PinBoneStep.h"

#include <Core/Move.h>
#include <IkRig/IkMath.h>
#include <PoseRetarget/PinBonePair.generated.h>
#include <PoseRetarget/PinBoneSettings.generated.h>
#include <PoseRetarget/RetargetDrivenCopy.h>

namespace rocks {

namespace {

// 리타깃 pose에서 뼈가 이보다 짧으면 늘어난 비율을 잴 수 없다(cm).
constexpr double MinimumPinLength = 1.0e-4;

using PinDriven = RetargetDrivenCopy<PinBoneSettings>;

bool PreparePins(PinBoneSettings& settings) noexcept {
    return settings.localOffset.IsFinite() && settings.globalOffset.IsFinite() &&
           settings.scaleOffset.IsFinite() &&
           goal_settings::Normalize(settings.localRotationOffset) &&
           goal_settings::Normalize(settings.globalRotationOffset);
}

} // namespace

Result<UniquePtr<RetargetStep>> PinBoneStep::Make(const PinBoneSettings& settings,
                                                  Allocator& allocator) noexcept {
    using Made = Result<UniquePtr<RetargetStep>>;
    auto made = UniquePtr<PinBoneStep>::TryMake(allocator, allocator);
    if (!made) {
        return Made::Failure(made.Error());
    }

    PinBoneSettings& copy = made.Value()->settings_;
    copy.fromSide = settings.fromSide;
    copy.copiesTranslation = settings.copiesTranslation;
    copy.translationMode = settings.translationMode;
    copy.copiesRotation = settings.copiesRotation;
    copy.rotationMode = settings.rotationMode;
    copy.copiesScale = settings.copiesScale;
    copy.movesChildren = settings.movesChildren;
    copy.localOffset = settings.localOffset;
    copy.localRotationOffset = settings.localRotationOffset;
    copy.globalOffset = settings.globalOffset;
    copy.globalRotationOffset = settings.globalRotationOffset;
    copy.scaleOffset = settings.scaleOffset;
    if (auto copied = copy.pins.TryAppend(settings.pins.View()); !copied) {
        return Made::Failure(copied.Error());
    }

    return Made::Success(Move(made.Value()));
}

Result<UniquePtr<RetargetStep>> PinBoneStep::CloneUnbound(Allocator& allocator) const noexcept {
    return Make(settings_, allocator);
}

Result<bool> PinBoneStep::Bind(RetargetBindContext& context) noexcept {
    if (!PreparePins(settings_)) {
        context.Report(RetargetBindIssue::Kind::InvalidSetting);
        return Result<bool>::Success(false);
    }

    if (!settings_.copiesTranslation && !settings_.copiesRotation &&
        (!settings_.copiesScale || ReadsSource())) {
        if (settings_.copiesScale) {
            // 원본에는 복사할 크기가 없다.
            context.Report(RetargetBindIssue::Kind::InvalidSetting);
        }

        return Result<bool>::Success(false);
    }

    const RetargetSkeleton& fromSkeleton = ReadsSource() ? context.Source() : context.Target();
    const auto referenceOf = [](const RetargetSkeleton& skeleton, int32 bone) noexcept {
        return bone < 0 ? Transform3d::Identity()
                        : skeleton.PoseComponent(static_cast<uint32>(bone));
    };
    for (const PinBonePair& pair : settings_.pins) {
        // 원본의 가상 본은 볼 수 있다. 대상의 가상 본은 pose가 끝난 뒤에 정해지므로 볼 수 없다.
        const int32 from = ReadsSource() ? fromSkeleton.Hierarchy().FindBone(pair.from)
                                         : context.FindBone(pair.from, RetargetSide::Target);
        if (from < 0 && ReadsSource()) {
            context.Report(RetargetBindIssue::Kind::MissingBone, pair.from, RetargetSide::Source);
        }

        const int32 to = context.FindBone(pair.to, RetargetSide::Target);
        if (from < 0 || to < 0) {
            continue;
        }

        Pin pin;
        pin.from = static_cast<uint32>(from);
        pin.to = static_cast<uint32>(to);
        pin.fromParent = fromSkeleton.Hierarchy().ParentIndex(pin.from);
        pin.toParent = context.Target().Hierarchy().ParentIndex(pin.to);
        Transform3d fromPose = referenceOf(fromSkeleton, from);
        const Transform3d toPose = referenceOf(context.Target(), to);
        if (ReadsSource()) {
            // 매 프레임의 원본에는 크기가 없다.
            fromPose.scale = Vec3d::One();
        }

        if (settings_.copiesTranslation &&
            settings_.translationMode == PinTranslationMode::PositionWithOffset) {
            const auto offset = fromPose.TryInverseTransformPoint(toPose.translation);
            if (!offset) {
                // 크기가 0인 본에는 붙일 자리가 없다.
                context.Report(RetargetBindIssue::Kind::InvalidSetting, pair.from,
                               settings_.fromSide);
                continue;
            }

            pin.offset = offset.Value();
        }

        pin.rotationOffset = ik_math::Renormalize(fromPose.rotation.Conjugate() * toPose.rotation);
        pin.fromLength =
            Distance(fromPose.translation, referenceOf(fromSkeleton, pin.fromParent).translation);
        pin.toLength =
            Distance(toPose.translation, referenceOf(context.Target(), pin.toParent).translation);
        if (auto added = pins_.TryPushBack(pin); !added) {
            return Result<bool>::Failure(added.Error());
        }
    }

    return Result<bool>::Success(!pins_.IsEmpty());
}

Transform3d PinBoneStep::FromTransform(const RetargetFrame& frame, int32 bone) const noexcept {
    if (bone < 0) {
        return Transform3d::Identity();
    }

    return ReadsSource() ? frame.source[static_cast<usize>(bone)]
                         : frame.target.Component(static_cast<uint32>(bone));
}

Vec3d PinBoneStep::MakePosition(const RetargetFrame& frame, const Pin& pin) const noexcept {
    const Transform3d from = FromTransform(frame, static_cast<int32>(pin.from));
    if (settings_.translationMode == PinTranslationMode::Position) {
        return from.translation;
    }

    if (settings_.translationMode == PinTranslationMode::PositionWithOffset) {
        return from.TransformPoint(pin.offset);
    }

    Vec3d bone = from.translation - FromTransform(frame, pin.fromParent).translation;
    if (settings_.translationMode == PinTranslationMode::BoneVectorAddLength) {
        bone += ik_math::SafeNormal(bone) * (pin.toLength - pin.fromLength);
    } else if (settings_.translationMode == PinTranslationMode::BoneVectorScaleLength &&
               pin.fromLength > MinimumPinLength) {
        bone *= pin.toLength / pin.fromLength;
    }

    return pin.toParent < 0
               ? bone
               : frame.target.Component(static_cast<uint32>(pin.toParent)).translation + bone;
}

Result<UniquePtr<RetargetDrivenSettings>>
PinBoneStep::CreateDrivenSettings(Allocator& allocator) const noexcept {
    return PinDriven::Make(settings_, PreparePins, allocator);
}

bool PinBoneStep::Run(RetargetFrame& frame, RetargetStepWork& work) const noexcept {
    const PinBoneSettings& settings = PinDriven::StepOf(work, settings_);
    IkPose& pose = frame.target;
    bool isMoved = true;
    for (const Pin& pin : pins_) {
        if (!pose.IsEvaluated(pin.to) || (!ReadsSource() && !pose.IsEvaluated(pin.from))) {
            continue;
        }

        const Transform3d from = FromTransform(frame, static_cast<int32>(pin.from));
        Quatd rotation = from.rotation;
        if (settings.rotationMode == PinRotationMode::RotationWithOffset) {
            rotation = rotation * pin.rotationOffset;
        }

        const Vec3d position =
            MakePosition(frame, pin) + rotation.RotateVector(Vec3d(settings.localOffset));
        Transform3d made = pose.Component(pin.to);
        if (settings.copiesTranslation) {
            made.translation =
                settings.globalRotationOffset.RotateVector(position) + Vec3d(settings.globalOffset);
        }

        if (settings.copiesRotation) {
            made.rotation = ik_math::Renormalize(settings.globalRotationOffset * rotation *
                                                 settings.localRotationOffset);
        }

        if (settings.copiesScale && !ReadsSource()) {
            made.scale = from.scale * Vec3d(settings.scaleOffset);
        }

        isMoved = (settings.movesChildren ? pose.MoveBone(pin.to, made)
                                          : pose.MoveBoneOnly(pin.to, made)) &&
                  isMoved;
    }

    return isMoved;
}

} // namespace rocks
