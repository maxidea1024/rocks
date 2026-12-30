#include <AnimationTools/AnimationClipAnalysis.h>

#include <Animation/Blend/AnimationBlendAnalysis.h>
#include <Animation/ClipSource.h>
#include <Animation/Skeleton.h>
#include <AnimationRuntime/ClipBinding.h>
#include <AnimationRuntime/ClipEvaluation.h>
#include <AnimationRuntime/Pose.h>
#include <AnimationRuntime/PoseSkeleton.h>
#include <AnimationRuntime/RequiredBones.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Transform.h>

// 클립에서 블렌드 축의 값을 재는 계산이다(Docs/Design/AnimationBlend 10.4절, UE
// PersonaBlendSpaceAnalysis.cpp).
namespace rocks {

namespace animation_clip_analysis {

constexpr uint32 AngleCount = AnimationBlendAnalysisAngleCount;
constexpr uint32 RollIndex = static_cast<uint32>(AnimationBlendAnalysisAngle::Roll);
constexpr uint32 PitchIndex = static_cast<uint32>(AnimationBlendAnalysisAngle::Pitch);
constexpr uint32 YawIndex = static_cast<uint32>(AnimationBlendAnalysisAngle::Yaw);

// 잴 자리나 기준 자리다: 본과 그 본 기준의 변환이다(소켓이 아니면 항등).
struct Place {
    uint16 bone = 0;
    Transform3d offset;
};

// 프레임 하나에서 잴 자리와 기준 자리의 변환이다(캐릭터 원점 기준).
struct FramePlaces {
    Transform3d target;
    Transform3d space;
};

// 방향의 세 각(도)이다. 번호는 AnimationBlendAnalysisAngle이다.
struct Angles {
    double values[AngleCount]{};
};

// 구간의 첫 프레임과 마지막 프레임이다.
struct FrameRange {
    uint32 first = 0;
    uint32 last = 0;

    double Count() const noexcept {
        return static_cast<double>(last - first + 1);
    }
};

bool IsRate(AnimationBlendAnalysisFunction function) noexcept {
    return function == AnimationBlendAnalysisFunction::Velocity ||
           function == AnimationBlendAnalysisFunction::AngularVelocity ||
           function == AnimationBlendAnalysisFunction::OrientationRate;
}

// 한 프레임으로는 잴 수 없는 함수인지다. 위치와 방향은 한 장짜리 조준 자세에서도 뜻이 있다.
bool NeedsTwoFrames(AnimationBlendAnalysisFunction function) noexcept {
    return function != AnimationBlendAnalysisFunction::Position &&
           function != AnimationBlendAnalysisFunction::Orientation;
}

// 저장된 열거 값이 범위 안인지 본다(손상된 에셋).
bool HasValidEnums(const AnimationBlendAnalysis& analysis) noexcept {
    const AnimationBlendAnalysisAxis axes[] = {analysis.axis, analysis.boneForward,
                                               analysis.boneRight, analysis.characterForward,
                                               analysis.characterUp};
    for (const AnimationBlendAnalysisAxis axis : axes) {
        if (static_cast<uint32>(axis) >= AnimationBlendAnalysisAxisCount) {
            return false;
        }
    }

    return static_cast<uint32>(analysis.function) < AnimationBlendAnalysisFunctionCount &&
           static_cast<uint32>(analysis.angle) < AnimationBlendAnalysisAngleCount &&
           static_cast<uint32>(analysis.space) < AnimationBlendAnalysisSpaceCount &&
           static_cast<uint32>(analysis.yawFrom) < AnimationBlendAnalysisYawCount;
}

// 두 축이 나란하면 방향을 정할 수 없다.
bool IsParallel(AnimationBlendAnalysisAxis first, AnimationBlendAnalysisAxis second) noexcept {
    constexpr uint32 AxesPerSign = 3;
    return static_cast<uint32>(first) % AxesPerSign == static_cast<uint32>(second) % AxesPerSign;
}

bool MeasuresOrientation(AnimationBlendAnalysisFunction function) noexcept {
    return function == AnimationBlendAnalysisFunction::Orientation ||
           function == AnimationBlendAnalysisFunction::DeltaOrientation ||
           function == AnimationBlendAnalysisFunction::OrientationRate;
}

Vec3d AxisDirection(AnimationBlendAnalysisAxis axis) noexcept {
    switch (axis) {
    case AnimationBlendAnalysisAxis::PlusX:
        return Vec3d(1.0, 0.0, 0.0);
    case AnimationBlendAnalysisAxis::PlusY:
        return Vec3d(0.0, 1.0, 0.0);
    case AnimationBlendAnalysisAxis::PlusZ:
        return Vec3d(0.0, 0.0, 1.0);
    case AnimationBlendAnalysisAxis::MinusX:
        return Vec3d(-1.0, 0.0, 0.0);
    case AnimationBlendAnalysisAxis::MinusY:
        return Vec3d(0.0, -1.0, 0.0);
    case AnimationBlendAnalysisAxis::MinusZ:
        return Vec3d(0.0, 0.0, -1.0);
    }

    return Vec3d::Zero();
}

double AngleDegrees(double y, double x) noexcept {
    return math::RadiansToDegrees(math::Atan2(y, x));
}

// 소켓이 있으면 소켓을, 없으면 본을 찾는다.
Result<Place> FindPlace(const PoseSkeleton& bones, Name bone, Name socket) noexcept {
    Place place;
    if (!socket.IsNone()) {
        const int32 index = bones.FindSocket(socket);
        if (index < 0) {
            return Result<Place>::Failure(ErrorCode::NotFound);
        }

        const PoseSocket& found = bones.Sockets()[static_cast<usize>(index)];
        if (found.bone < 0) {
            return Result<Place>::Failure(ErrorCode::NotFound);
        }

        place.bone = static_cast<uint16>(found.bone);
        place.offset = found.local.ToTransform3d();
        return Result<Place>::Success(place);
    }

    const int32 index = bone.IsNone() ? -1 : bones.FindBone(bone);
    if (index < 0) {
        return Result<Place>::Failure(ErrorCode::NotFound);
    }

    place.bone = static_cast<uint16>(index);
    return Result<Place>::Success(place);
}

// 클립의 프레임마다 잴 자리와 기준 자리를 구한다. 잴 본에서 root까지만 계산한다.
class PlaceReader final {
public:
    explicit PlaceReader(Allocator& allocator) noexcept
        : bones_(allocator), binding_(allocator), required_(allocator), pose_(allocator),
          component_(allocator) {
    }

    Result<void> Initialize(const AnimationClipAnalysisInput& input,
                            const AnimationBlendAnalysis& analysis) noexcept {
        Allocator& allocator = component_.GetAllocator();
        PoseSkeletonReport skeletonReport(allocator);
        if (auto built = BuildPoseSkeleton(*input.skeleton, bones_, skeletonReport); !built) {
            return built;
        }

        auto target = FindPlace(bones_, analysis.bone, analysis.socket);
        if (!target) {
            return Result<void>::Failure(target.Error());
        }

        target_ = target.Value();
        hasSpace_ = analysis.space != AnimationBlendAnalysisSpace::Component;
        if (hasSpace_) {
            auto space = FindPlace(bones_, analysis.spaceBone, analysis.spaceSocket);
            if (!space) {
                return Result<void>::Failure(space.Error());
            }

            space_ = space.Value();
        }

        ClipBindingReport bindingReport(allocator);
        if (auto bound = BuildClipBinding(bones_, *input.skeleton, *input.playback,
                                          input.retargetSource, binding_, bindingReport);
            !bound) {
            return bound;
        }

        const uint16 used[] = {target_.bone, hasSpace_ ? space_.bone : target_.bone};
        if (auto built = BuildBoneChains(bones_, used, required_); !built) {
            return built;
        }

        if (auto reset = pose_.Reset(bones_); !reset) {
            return reset;
        }

        if (auto sized = component_.TryResize(bones_.BoneCount()); !sized) {
            return sized;
        }

        playback_ = input.playback;
        context_.interpolation = input.interpolation;
        return Result<void>::Success();
    }

    // 프레임 frame의 두 자리다. 공간이 Component면 기준 자리는 항등이다.
    FramePlaces Read(uint32 frame) noexcept {
        context_.seconds = static_cast<double>(frame) / playback_->sampleRate.AsDecimal();
        EvaluateClipPose(bones_, binding_, *playback_, required_, context_, pose_.Local(),
                         component_.View());
        FillComponentSpace(bones_, pose_.Local(), required_.Component(), component_.View());
        FramePlaces places;
        places.target = Of(target_);
        if (hasSpace_) {
            places.space = Of(space_);
        }

        return places;
    }

private:
    Transform3d Of(const Place& place) const noexcept {
        return Transform3d::MultiplyDiscardShear(place.offset,
                                                 component_[place.bone].ToTransform3d());
    }

    PoseSkeleton bones_;
    ClipBinding binding_;
    RequiredBones required_;
    Pose pose_;
    Array<Transform3f> component_;
    const ClipPlayback* playback_ = nullptr;
    // root motion 설정을 기본값(고정하지 않음)으로 두어 실제로 간 자리를 얻는다.
    ClipPoseContext context_;
    Place target_;
    Place space_;
    bool hasSpace_ = false;
};

Result<Vec3d> RelativePosition(const Transform3d& target, const Transform3d& space) noexcept {
    auto position = space.TryInverseTransformPoint(target.translation);
    if (!position) {
        return Result<Vec3d>::Failure(ErrorCode::CorruptData);
    }

    return position;
}

// 기준 자리에서 본 방향의 세 각이다(UE CalculateBoneOrientation).
Angles MeasureAngles(const Transform3d& target, const Transform3d& space,
                     const AnimationBlendAnalysis& analysis) noexcept {
    const Vec3d forward = space.TransformDirection(AxisDirection(analysis.characterForward));
    const Vec3d up = space.TransformDirection(AxisDirection(analysis.characterUp));
    const Vec3d right = Cross(up, forward);
    const Vec3d aim = target.TransformDirection(AxisDirection(analysis.boneForward));
    const Vec3d aimRight = target.TransformDirection(AxisDirection(analysis.boneRight));

    // AimDirection은 위나 아래로 크게 겨눠도 안정적이도록 본의 오른쪽 축에서 Yaw를 구한다.
    const double yaw = analysis.yawFrom == AnimationBlendAnalysisYaw::AimDirection
                           ? AngleDegrees(-Dot(aimRight, forward), Dot(aimRight, right))
                           : AngleDegrees(Dot(aim, right), Dot(aim, forward));

    // Yaw를 되돌려 Pitch를, Pitch까지 되돌려 Roll을 얻는다.
    const Quatd yawRotation = Quatd::FromUnitAxisAngle(up, math::DegreesToRadians(yaw));
    const Vec3d level = yawRotation.UnrotateVector(aim);
    const double pitch = AngleDegrees(Dot(level, up), Dot(level, forward));
    const Quatd pitchRotation = Quatd::FromUnitAxisAngle(right, -math::DegreesToRadians(pitch));
    const Vec3d levelRight = pitchRotation.UnrotateVector(yawRotation.UnrotateVector(aimRight));

    Angles angles;
    angles.values[RollIndex] = AngleDegrees(-Dot(levelRight, up), Dot(levelRight, right));
    angles.values[PitchIndex] = pitch;
    angles.values[YawIndex] = yaw;
    return angles;
}

// 위치를 재는 두 함수다.
Result<Vec3d> MeasurePosition(PlaceReader& reader, const FrameRange& range,
                              const AnimationBlendAnalysis& analysis) noexcept {
    const FramePlaces first = reader.Read(range.first);
    if (analysis.function == AnimationBlendAnalysisFunction::DeltaPosition) {
        // 두 자세 모두 구간 첫 프레임의 기준으로 잰다(UE와 같다).
        auto start = RelativePosition(first.target, first.space);
        if (!start) {
            return start;
        }

        auto end = RelativePosition(reader.Read(range.last).target, first.space);
        if (!end) {
            return end;
        }

        return Result<Vec3d>::Success(end.Value() - start.Value());
    }

    const bool fixed = analysis.space == AnimationBlendAnalysisSpace::Fixed;
    Vec3d sum = Vec3d::Zero();
    for (uint32 frame = range.first; frame <= range.last; ++frame) {
        const FramePlaces places = reader.Read(frame);
        auto position = RelativePosition(places.target, fixed ? first.space : places.space);
        if (!position) {
            return position;
        }

        sum = sum + position.Value();
    }

    return Result<Vec3d>::Success(sum / range.Count());
}

// 이웃한 두 프레임의 차이를 구간에서 평균한 이동이나 회전(도)이다. 한 프레임의 값이다.
Result<Vec3d> MeasureMotion(PlaceReader& reader, const FrameRange& range,
                            const AnimationBlendAnalysis& analysis) noexcept {
    const bool angular = analysis.function == AnimationBlendAnalysisFunction::AngularVelocity;
    FramePlaces current = reader.Read(range.first);
    const Transform3d fixedSpace = current.space;
    Vec3d sum = Vec3d::Zero();
    for (uint32 frame = range.first; frame <= range.last; ++frame) {
        const FramePlaces next = reader.Read(frame + 1);
        const Transform3d space =
            analysis.space == AnimationBlendAnalysisSpace::Fixed ? fixedSpace : current.space;
        const Transform3d nextSpace =
            analysis.space == AnimationBlendAnalysisSpace::Moving ? next.space : space;
        if (angular) {
            const Quatd from = space.rotation.Conjugate() * current.target.rotation;
            const Quatd to = nextSpace.rotation.Conjugate() * next.target.rotation;
            // ToAxisAngle은 두 회전 사이의 짧은 쪽을 낸다.
            Vec3d axis;
            double radians = 0.0;
            (to * from.Conjugate()).ToAxisAngle(axis, radians);
            sum = sum + axis * math::RadiansToDegrees(radians);
        } else {
            auto from = RelativePosition(current.target, space);
            if (!from) {
                return from;
            }

            auto to = RelativePosition(next.target, nextSpace);
            if (!to) {
                return to;
            }

            sum = sum + (to.Value() - from.Value());
        }

        current = next;
    }

    return Result<Vec3d>::Success(sum / range.Count());
}

// 방향을 재는 두 함수(Orientation, DeltaOrientation)다.
double MeasureOrientation(PlaceReader& reader, const FrameRange& range,
                          const AnimationBlendAnalysis& analysis) noexcept {
    const uint32 angle = static_cast<uint32>(analysis.angle);
    const FramePlaces first = reader.Read(range.first);
    const double start = MeasureAngles(first.target, first.space, analysis).values[angle];
    const bool fixed = analysis.space == AnimationBlendAnalysisSpace::Fixed;
    if (analysis.function == AnimationBlendAnalysisFunction::DeltaOrientation) {
        const FramePlaces last = reader.Read(range.last);
        const double end =
            MeasureAngles(last.target, fixed ? first.space : last.space, analysis).values[angle];
        return math::FindDeltaAngleDegrees(start, end);
    }

    double value = start;
    double sum = start;
    for (uint32 frame = range.first + 1; frame <= range.last; ++frame) {
        const FramePlaces places = reader.Read(frame);
        const double measured =
            MeasureAngles(places.target, fixed ? first.space : places.space, analysis)
                .values[angle];
        value += math::FindDeltaAngleDegrees(value, measured);
        sum += value;
    }

    return math::UnwindDegrees(sum / range.Count());
}

// 이웃한 두 프레임의 각 차이를 구간에서 평균한 값(도)이다.
double MeasureOrientationStep(PlaceReader& reader, const FrameRange& range,
                              const AnimationBlendAnalysis& analysis) noexcept {
    const uint32 angle = static_cast<uint32>(analysis.angle);
    FramePlaces current = reader.Read(range.first);
    const Transform3d fixedSpace = current.space;
    double sum = 0.0;
    for (uint32 frame = range.first; frame <= range.last; ++frame) {
        const FramePlaces next = reader.Read(frame + 1);
        const Transform3d space =
            analysis.space == AnimationBlendAnalysisSpace::Fixed ? fixedSpace : current.space;
        const Transform3d nextSpace =
            analysis.space == AnimationBlendAnalysisSpace::Moving ? next.space : space;
        const double from = MeasureAngles(current.target, space, analysis).values[angle];
        const double to = MeasureAngles(next.target, nextSpace, analysis).values[angle];
        sum += math::FindDeltaAngleDegrees(from, to);
        current = next;
    }

    return sum / range.Count();
}

// 비율을 프레임으로 바꾼다. 빠르기를 재는 함수는 다음 프레임도 읽으므로 하나 앞까지다.
FrameRange SelectFrames(const AnimationBlendAnalysis& analysis, uint32 frameCount) noexcept {
    const uint32 limit = IsRate(analysis.function) ? frameCount - 1 : frameCount;
    const auto select = [&](float fraction, uint32 lowest) noexcept {
        const double frame =
            math::Floor(static_cast<double>(static_cast<float>(frameCount) * fraction));
        return static_cast<uint32>(
            math::Clamp(frame, static_cast<double>(lowest), static_cast<double>(limit)));
    };
    FrameRange range;
    range.first = select(analysis.startFraction, 0);
    range.last = select(analysis.endFraction, range.first);
    return range;
}

} // namespace animation_clip_analysis

Result<float> AnalyzeAnimationClip(const AnimationClipAnalysisInput& input,
                                   const AnimationBlendAnalysis& analysis) noexcept {
    using namespace animation_clip_analysis;
    if (input.skeleton == nullptr || input.playback == nullptr || !HasValidEnums(analysis) ||
        !math::IsFinite(analysis.startFraction) || !math::IsFinite(analysis.endFraction) ||
        !math::IsFinite(input.clipRateScale) || !math::IsFinite(input.sampleRateScale)) {
        return Result<float>::Failure(ErrorCode::InvalidArgument);
    }

    const uint32 sampleCount = input.playback->sampleCount;
    if (analysis.function == AnimationBlendAnalysisFunction::None || sampleCount == 0 ||
        (sampleCount == 1 && NeedsTwoFrames(analysis.function))) {
        return Result<float>::Failure(ErrorCode::NotReady);
    }

    if (MeasuresOrientation(analysis.function) &&
        (IsParallel(analysis.boneForward, analysis.boneRight) ||
         IsParallel(analysis.characterForward, analysis.characterUp))) {
        return Result<float>::Failure(ErrorCode::InvalidArgument);
    }

    PlaceReader reader(input.playback->tracks.GetAllocator());
    if (auto ready = reader.Initialize(input, analysis); !ready) {
        return Result<float>::Failure(ready.Error());
    }

    const FrameRange range = SelectFrames(analysis, sampleCount - 1);
    double value = 0.0;
    switch (analysis.function) {
    case AnimationBlendAnalysisFunction::None:
        break;
    case AnimationBlendAnalysisFunction::Position:
    case AnimationBlendAnalysisFunction::DeltaPosition: {
        auto measured = MeasurePosition(reader, range, analysis);
        if (!measured) {
            return Result<float>::Failure(measured.Error());
        }

        value = Dot(measured.Value(), AxisDirection(analysis.axis));
        break;
    }
    case AnimationBlendAnalysisFunction::Velocity:
    case AnimationBlendAnalysisFunction::AngularVelocity: {
        auto measured = MeasureMotion(reader, range, analysis);
        if (!measured) {
            return Result<float>::Failure(measured.Error());
        }

        value = Dot(measured.Value(), AxisDirection(analysis.axis));
        break;
    }
    case AnimationBlendAnalysisFunction::Orientation:
    case AnimationBlendAnalysisFunction::DeltaOrientation:
        value = MeasureOrientation(reader, range, analysis);
        break;
    case AnimationBlendAnalysisFunction::OrientationRate:
        value = MeasureOrientationStep(reader, range, analysis);
        break;
    }

    if (IsRate(analysis.function)) {
        value *= input.playback->sampleRate.AsDecimal() * static_cast<double>(input.clipRateScale) *
                 static_cast<double>(input.sampleRateScale);
    }

    const float result = static_cast<float>(value);
    return math::IsFinite(result) ? Result<float>::Success(result)
                                  : Result<float>::Failure(ErrorCode::CorruptData);
}

Result<void> BuildClipAnalysisPlayback(const ClipSource& source, const Skeleton& skeleton,
                                       ClipInterpolation interpolation,
                                       ClipPlayback& out) noexcept {
    ClipBuildInput input;
    input.source = &source;
    input.skeleton = &skeleton;
    input.targetRate = source.frameRate;
    input.interpolation = interpolation;
    ClipBuildReport report(out.tracks.GetAllocator());
    return BuildClipPlayback(input, out, report);
}

} // namespace rocks
