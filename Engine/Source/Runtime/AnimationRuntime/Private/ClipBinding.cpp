#include "Attributes/AnimationAttributeSetAccess.h"
#include "PoseMath.h"
#include <Animation/ClipSource.h>
#include <AnimationRuntime/ClipBinding.h>
#include <AnimationRuntime/PoseSkeleton.h>
#include <Core/Algorithms.h>
#include <Core/Math/VectorUtility.h>

namespace rocks {

namespace {

// AnimationScaled 원본 이동 길이 하한이다(UE UE_KINDA_SMALL_NUMBER — AnimationDecompression.cpp).
constexpr double ScaledMinSourceLength = 1.0e-4;
// OrientAndScale 길이 곱 0 판정이다(UE FMath::IsNearlyZero 기본 UE_SMALL_NUMBER).
constexpr double OrientAndScaleMinLengthProduct = 1.0e-8;

bool NearlyEqual(const Vec3d& a, const Vec3d& b, double tolerance) noexcept {
    return math::Abs(a.x - b.x) <= tolerance && math::Abs(a.y - b.y) <= tolerance &&
           math::Abs(a.z - b.z) <= tolerance;
}

Vec3d ToDouble(const Vec3& value) noexcept {
    return Vec3d(value.x, value.y, value.z);
}

Vec3 ToFloat(const Vec3d& value) noexcept {
    return Vec3(static_cast<float>(value.x), static_cast<float>(value.y),
                static_cast<float>(value.z));
}

// mode의 미리 계산 값을 entry에 쓴다(Docs/Design/AnimationRuntime 5.1절).
void PrepareRetarget(const Transform& source, const Transform3f& target,
                     ClipTrackBinding& entry) noexcept {
    const Vec3d targetTranslation = ToDouble(target.translation);
    switch (entry.mode) {
    case BoneTranslationRetarget::AnimationScaled: {
        const double sourceLength = source.translation.Length();
        if (sourceLength > ScaledMinSourceLength) {
            entry.retarget = true;
            entry.translationScale = static_cast<float>(targetTranslation.Length() / sourceLength);
        }

        break;
    }
    case BoneTranslationRetarget::AnimationRelative: {
        const Quatd targetRotation(target.rotation);
        entry.retarget = true;
        entry.rotationDelta = Quat(source.rotation.Conjugate() * targetRotation);
        entry.translationDelta = ToFloat(targetTranslation - source.translation);
        const Vec3d targetScale = ToDouble(target.scale);
        entry.scaleFactor = ToFloat(
            Vec3d(targetScale.x * animation_runtime_detail::SafeScaleReciprocal(source.scale.x),
                  targetScale.y * animation_runtime_detail::SafeScaleReciprocal(source.scale.y),
                  targetScale.z * animation_runtime_detail::SafeScaleReciprocal(source.scale.z)));
        break;
    }
    case BoneTranslationRetarget::OrientAndScale: {
        if (NearlyEqual(source.translation, targetTranslation,
                        animation_runtime_detail::OrientAndScalePrecision)) {
            break;
        }

        const double sourceLength = source.translation.Length();
        const double targetLength = targetTranslation.Length();
        if (math::Abs(sourceLength * targetLength) <= OrientAndScaleMinLengthProduct) {
            break;
        }

        entry.retarget = true;
        entry.orientRotation = Quat(math::FindBetweenNormals(source.translation / sourceLength,
                                                             targetTranslation / targetLength));
        entry.translationScale = static_cast<float>(targetLength / sourceLength);
        entry.sourceTranslation = ToFloat(source.translation);
        entry.targetTranslation = target.translation;
        break;
    }
    case BoneTranslationRetarget::Animation:
    case BoneTranslationRetarget::Skeleton:
        break;
    }
}

// UE FTransform::Inverse(TransformVectorized.h:363·1423): scale 성분 하나라도 |s| > 1e-8이면
// InverseFast(회전 켤레, scale 역수(1e-8 이하는 0), 이동 = −켤레.RotateVector(scale⁻¹ · 이동)),
// 아니면 항등.
Transform InverseLikeUe(const Transform& value) noexcept {
    const Vec3d& scale = value.scale;
    if (!(math::Abs(scale.x) > animation_runtime_detail::ScaleReciprocalSmallNumber ||
          math::Abs(scale.y) > animation_runtime_detail::ScaleReciprocalSmallNumber ||
          math::Abs(scale.z) > animation_runtime_detail::ScaleReciprocalSmallNumber)) {
        return Transform(Quatd::Identity(), Vec3d::Zero(), Vec3d::One());
    }

    const Vec3d inverseScale(animation_runtime_detail::SafeScaleReciprocal(scale.x),
                             animation_runtime_detail::SafeScaleReciprocal(scale.y),
                             animation_runtime_detail::SafeScaleReciprocal(scale.z));
    const Quatd inverseRotation = value.rotation.Conjugate();
    const Vec3d translation = -inverseRotation.RotateVector(inverseScale * value.translation);
    return Transform(inverseRotation, translation, inverseScale);
}

bool NeedsSourcePose(BoneTranslationRetarget mode) noexcept {
    return mode == BoneTranslationRetarget::AnimationScaled ||
           mode == BoneTranslationRetarget::AnimationRelative ||
           mode == BoneTranslationRetarget::OrientAndScale;
}

// 속성마다 메시 본을 찾아 열쇠의 순서로 둔다. 메시에 없는 본의 것은 뺀다.
Result<void> BindAttributes(const PoseSkeleton& bones, Span<const ClipPlaybackAttribute> attributes,
                            Array<ClipAttributeBinding>& out) noexcept {
    if (auto reserved = out.TryReserve(attributes.Size()); !reserved) {
        return reserved;
    }

    for (uint32 index = 0; index < attributes.Size(); ++index) {
        const int32 bone = bones.FindBone(attributes[index].bone);
        if (bone >= 0) {
            // 자리를 미리 잡았으므로 실패하지 않는다.
            (void)out.TryPushBack({.attribute = index, .bone = static_cast<uint16>(bone)});
        }
    }

    const auto keyOf = [&](const ClipAttributeBinding& entry) noexcept {
        const ClipPlaybackAttribute& attribute = attributes[entry.attribute];
        return AnimationAttributeKey{entry.bone, attribute.name, attribute.type};
    };
    algo::Sort(out.View(), [&](const ClipAttributeBinding& left,
                               const ClipAttributeBinding& right) noexcept {
        return animation_runtime_detail::AnimationAttributeKeyLess(keyOf(left), keyOf(right));
    });
    return Result<void>::Success();
}

} // namespace

const char* ClipBindingWarningName(ClipBindingWarningKind kind) noexcept {
    switch (kind) {
    case ClipBindingWarningKind::RetargetSourceMissing:
        return "RetargetSourceMissing";
    case ClipBindingWarningKind::RetargetPoseMissingBone:
        return "RetargetPoseMissingBone";
    }

    return "Unknown";
}

ClipBinding::ClipBinding(Allocator& allocator) noexcept
    : tracks_(allocator), scaledTranslationRatios_(allocator), attributes_(allocator) {
}

Result<void> BuildClipBinding(const PoseSkeleton& bones, const Skeleton& skeleton,
                              const ClipPlayback& playback, Name retargetSource, ClipBinding& out,
                              ClipBindingReport& report) noexcept {
    // 스켈레톤 객체의 본 수와 기준 pose 길이는 로드 검증이 맞춘다. 다르면 거부한다.
    if (skeleton.bones.bones.Size() != skeleton.bones.referencePose.Size()) {
        report.warnings.Clear();
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return BuildClipBinding(bones, skeleton.bones.referencePose.View(),
                            skeleton.retargetSources.View(), playback, retargetSource, out, report);
}

Result<void> BuildClipBinding(const PoseSkeleton& bones, Span<const Transform> skeletonReference,
                              Span<const NamedReferencePose> retargetSources,
                              const ClipPlayback& playback, Name retargetSource, ClipBinding& out,
                              ClipBindingReport& report) noexcept {
    report.warnings.Clear();
    const usize skeletonCount = skeletonReference.Size();
    if (skeletonCount == 0 || skeletonCount != bones.SkeletonBoneCount() ||
        playback.trackToBone.Size() != playback.tracks.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const uint16 skeletonBone : playback.trackToBone) {
        if (skeletonBone >= skeletonCount) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    // 리타깃 원본 pose(UE USkeleton::GetRefLocalPoses(RetargetSource)).
    Span<const Transform> sourcePose = skeletonReference;
    if (!retargetSource.IsNone()) {
        bool found = false;
        for (const NamedReferencePose& named : retargetSources) {
            if (named.name == retargetSource) {
                sourcePose = named.pose.View();
                found = true;
                break;
            }
        }

        if (!found) {
            ClipBindingWarning warning;
            warning.kind = ClipBindingWarningKind::RetargetSourceMissing;
            if (auto warned = report.warnings.TryPushBack(warning); !warned) {
                return warned;
            }
        }
    }

    ClipBinding built(out.tracks_.GetAllocator());
    if (auto reserved = built.tracks_.TryReserve(playback.tracks.Size()); !reserved) {
        return reserved;
    }

    const Span<const Transform3f> reference = bones.ReferenceLocal();
    for (usize track = 0; track < playback.trackToBone.Size(); ++track) {
        const uint16 skeletonBone = playback.trackToBone[track];
        if (skeletonBone == 0) {
            built.rootTrack_ = static_cast<int32>(track);
        }

        ClipTrackBinding entry;
        entry.bone = bones.SkeletonToMesh(skeletonBone);
        if (entry.bone >= 0) {
            entry.mode = bones.RetargetMode(static_cast<uint32>(entry.bone));
            if (NeedsSourcePose(entry.mode)) {
                if (skeletonBone < sourcePose.Size()) {
                    PrepareRetarget(sourcePose[skeletonBone], reference[entry.bone], entry);
                } else {
                    ClipBindingWarning warning;
                    warning.kind = ClipBindingWarningKind::RetargetPoseMissingBone;
                    warning.index = skeletonBone;
                    if (auto warned = report.warnings.TryPushBack(warning); !warned) {
                        return warned;
                    }
                }
            }
        }

        // 용량을 미리 잡았으므로 실패하지 않는다.
        (void)built.tracks_.TryPushBack(entry);
    }

    if (auto resized = built.scaledTranslationRatios_.TryResize(bones.BoneCount()); !resized) {
        return resized;
    }

    for (uint32 bone = 0; bone < bones.BoneCount(); ++bone) {
        built.scaledTranslationRatios_[bone] = 1.0f;
        const int32 skeletonBone = bones.MeshToSkeleton(bone);
        if (skeletonBone < 0 ||
            bones.RetargetMode(bone) != BoneTranslationRetarget::AnimationScaled ||
            static_cast<usize>(skeletonBone) >= sourcePose.Size()) {
            continue;
        }

        ClipTrackBinding scaled;
        scaled.mode = BoneTranslationRetarget::AnimationScaled;
        PrepareRetarget(sourcePose[skeletonBone], reference[bone], scaled);
        if (scaled.retarget) {
            built.scaledTranslationRatios_[bone] = scaled.translationScale;
        }
    }

    if (auto bound = BindAttributes(bones, playback.attributes.View(), built.attributes_); !bound) {
        return bound;
    }

    built.boneCount_ = bones.BoneCount();
    // 스켈레톤 본은 1개 이상이다(위에서 빈 기준 pose를 거부했다).
    const Transform& root = skeletonReference[0];
    built.rootReference_ = root.RoundToTransform3f();
    built.rootToComponent_ = InverseLikeUe(root).RoundToTransform3f();
    out = Move(built);
    return Result<void>::Success();
}

} // namespace rocks
