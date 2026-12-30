#include "PoseMath.h"

#include <AnimationRuntime/CurveBlend.h>
#include <AnimationRuntime/InertialOffset.h>
#include <AnimationRuntime/PoseBlendProfile.h>
#include <AnimationRuntime/PoseInertializer.h>
#include <AnimationRuntime/PoseSkeleton.h>
#include <AnimationRuntime/RequiredBones.h>
#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>

namespace rocks {

namespace pose_inertializer {

// 이보다 작은 차이와 시간은 0으로 본다(UE UE_KINDA_SMALL_NUMBER).
constexpr float SmallNumber = 1.0e-4f;
// 컴포넌트의 회전 차이에서 반각의 코사인이 이보다 작으면(약 5도) 크게 돌았다고 본다(UE).
constexpr double TurnedHalfCosine = 0.999;
// 본 번호 0은 root다.
constexpr usize RootBone = 0;

float BoneDuration(float duration, BoneBlendProfileMode mode, float scale) noexcept {
    // 0에 가까운 scale로는 나누지 않는다(UE UE_SMALL_NUMBER).
    constexpr float MinDivisor = 1.0e-8f;
    if (mode == BoneBlendProfileMode::TimeFactor) {
        return duration * scale;
    }

    return scale > MinDivisor ? duration / scale : duration;
}

// 회전이 axis를 축으로 돈 각이다((−pi, pi], UE GetTwistAngle).
float TwistAngle(const Quat& rotation, const Vec3& axis) noexcept {
    const float sine = Dot(axis, Vec3(rotation.x, rotation.y, rotation.z));
    return math::UnwindRadians(2.0f * math::Atan2(sine, rotation.w));
}

// root 본의 차이를 어느 공간에서 재는지다(UE EInertializationSpace).
enum class RootSpace : uint8 {
    Component,
    WorldRotation,
    World
};

// component가 from일 때의 root local을, 지금 component to에서 같은 월드 자리에 있는 값으로 바꾼다.
Transform3f MoveRoot(const Transform3f& root, const Transform& from, const Transform& to,
                     RootSpace space) noexcept {
    if (space == RootSpace::World) {
        const Transform3d relative =
            from.ToTransform3d().RelativeToDiscardShear(to.ToTransform3d());
        return Transform3d::MultiplyDiscardShear(root.ToTransform().ToTransform3d(), relative)
            .RoundToTransform3f();
    }

    Transform3f moved = root;
    if (space == RootSpace::WorldRotation) {
        moved.rotation = Quat(to.rotation.Conjugate() * from.rotation * Quatd(root.rotation));
    }

    return moved;
}

bool HasTurned(const Transform& from, const Transform& to) noexcept {
    return math::Abs((from.rotation * to.rotation.Conjugate()).w) < TurnedHalfCosine;
}

} // namespace pose_inertializer

PoseInertializer::PoseInertializer(Allocator& allocator) noexcept
    : newest_(allocator), older_(allocator), requests_(allocator), bones_(allocator),
      boneDurations_(allocator), curves_(allocator) {
}

Result<void> PoseInertializer::Request(float duration, Name boneProfile) noexcept {
    if (!math::IsFinite(duration) || duration < 0.0f) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (PendingRequest& request : requests_) {
        if (request.boneProfile == boneProfile) {
            request.duration = math::Min(request.duration, duration);
            return Result<void>::Success();
        }
    }

    PendingRequest request;
    request.duration = duration;
    request.boneProfile = boneProfile;
    return requests_.TryPushBack(request);
}

void PoseInertializer::AddTime(float seconds) noexcept {
    ROCKS_ASSERT(math::IsFinite(seconds) && seconds >= 0.0f);
    deltaSeconds_ += seconds;
}

Result<void> PoseInertializer::Seed(const PoseInertializerFrame& frame,
                                    Span<const Transform3f> local,
                                    const CurveSet& curves) noexcept {
    ROCKS_ASSERT(frame.bones != nullptr && frame.required != nullptr);
    ROCKS_ASSERT(local.Size() == frame.bones->BoneCount());
    if (newest_.isFilled) {
        return Result<void>::Success();
    }

    if (auto prepared = PrepareSnapshot(newest_, local.Size(), curves.Size()); !prepared) {
        return prepared;
    }

    Record(frame, local, curves, 0.0f, newest_);
    return Result<void>::Success();
}

Result<void> PoseInertializer::Apply(const PoseInertializerFrame& frame, Span<Transform3f> local,
                                     CurveSet& curves) noexcept {
    ROCKS_ASSERT(frame.bones != nullptr && frame.required != nullptr);
    ROCKS_ASSERT(local.Size() == frame.bones->BoneCount());
    // 본 수가 달라졌으면 다른 메시다.
    ROCKS_ASSERT(!newest_.isFilled || newest_.local.Size() == local.Size());
    if (auto prepared = Prepare(frame, curves); !prepared) {
        Reset();
        return prepared;
    }

    const bool begins = !requests_.IsEmpty() && newest_.isFilled;
    if (begins) {
        BeginRequests(frame);
    }

    requests_.Clear();
    if (active_) {
        elapsed_ += deltaSeconds_;
        // 끊기지 않고 흐른 시간만큼 잃은 시간을 갚는다.
        deficit_ = elapsed_ >= duration_ ? 0.0f : math::Max(deficit_ - deltaSeconds_, 0.0f);
        if (elapsed_ >= maxDuration_) {
            Deactivate();
        }
    }

    const bool teleported = IsTeleport(frame, local);
    if (teleported && begins) {
        Deactivate();
    }

    if (active_) {
        if (begins) {
            MeasureOffsets(frame, local, curves);
        }

        AddOffsets(frame, local, curves);
    }

    // 시간이 흐르지 않았으면 같은 순간을 다시 평가한 것이다. 그런데도 자세가 달라졌거나 텔레포트한
    // 프레임의 속도는 쓰지 않는다.
    const bool replaces = newest_.isFilled && deltaSeconds_ == 0.0f && !teleported;
    float deltaSeconds = teleported ? 0.0f : deltaSeconds_;
    if (replaces && !HasJumped(frame, local, curves)) {
        deltaSeconds = newest_.deltaSeconds;
    }

    if (!replaces && newest_.isFilled) {
        Snapshot reused = Move(older_);
        older_ = Move(newest_);
        newest_ = Move(reused);
    }

    Record(frame, local, curves, deltaSeconds, newest_);
    deltaSeconds_ = 0.0f;
    return Result<void>::Success();
}

void PoseInertializer::Reset() noexcept {
    ForgetHistory();
    requests_.Clear();
}

void PoseInertializer::ForgetHistory() noexcept {
    Deactivate();
    newest_.isFilled = false;
    older_.isFilled = false;
    deltaSeconds_ = 0.0f;
}

void PoseInertializer::Deactivate() noexcept {
    active_ = false;
    elapsed_ = 0.0f;
    duration_ = 0.0f;
    maxDuration_ = 0.0f;
    deficit_ = 0.0f;
    curves_.Clear();
}

Result<void> PoseInertializer::PrepareSnapshot(Snapshot& snapshot, usize boneCount,
                                               uint32 curveCount) noexcept {
    // 채워진 기록은 길이가 같으므로 내용이 그대로다.
    if (snapshot.local.Size() != boneCount) {
        if (auto sized = snapshot.local.TryResize(boneCount); !sized) {
            return sized;
        }
    }

    if (snapshot.hasBone.Size() != boneCount) {
        if (auto sized = snapshot.hasBone.TryResize(boneCount); !sized) {
            return sized;
        }
    }

    return snapshot.curves.TryReserve(curveCount);
}

Result<void> PoseInertializer::Prepare(const PoseInertializerFrame& frame,
                                       CurveSet& curves) noexcept {
    const usize boneCount = frame.bones->BoneCount();
    // 진행 중이던 차이를 쓰거나, 새 pose와 앞 기록에 있는 커브마다 차이를 하나 만든다.
    const uint32 offsetCount =
        math::Max(static_cast<uint32>(curves_.Size()), curves.Size() + newest_.curves.Size());
    const uint32 curveCount = curves.Size() + offsetCount;
    if (auto reserved = curves.TryReserve(curveCount); !reserved) {
        return reserved;
    }

    Snapshot* const snapshots[] = {&newest_, &older_};
    for (Snapshot* snapshot : snapshots) {
        if (auto prepared = PrepareSnapshot(*snapshot, boneCount, curveCount); !prepared) {
            return prepared;
        }
    }

    if (bones_.Size() != boneCount) {
        if (auto sized = bones_.TryResize(boneCount); !sized) {
            return sized;
        }
    }

    if (boneDurations_.Size() != boneCount) {
        if (auto sized = boneDurations_.TryResize(boneCount); !sized) {
            return sized;
        }
    }

    return curves_.TryReserve(offsetCount);
}

void PoseInertializer::BeginRequests(const PoseInertializerFrame& frame) noexcept {
    // 연달아 끊으면 목표가 계속 바뀌어 자세가 무너진다. 두 번째 끊김부터 앞에서 남은 시간을 뺀다.
    float lost = 0.0f;
    if (active_) {
        const bool isRepeated = deficit_ > 0.0f;
        deficit_ = math::Max(duration_ - elapsed_, 0.0f);
        lost = isRepeated ? deficit_ : 0.0f;
    }

    active_ = true;
    elapsed_ = 0.0f;
    for (usize index = 0; index < requests_.Size(); ++index) {
        const PendingRequest& request = requests_[index];
        const float duration = math::Max(request.duration - lost, 0.0f);
        const PoseBlendProfile* profile = request.boneProfile.IsNone()
                                              ? nullptr
                                              : frame.bones->FindBlendProfile(request.boneProfile);
        duration_ = index == 0 ? duration : math::Min(duration_, duration);
        for (usize bone = 0; bone < boneDurations_.Size(); ++bone) {
            const float boneDuration =
                profile == nullptr ? duration
                                   : pose_inertializer::BoneDuration(duration, profile->mode,
                                                                     profile->scales[bone]);
            boneDurations_[bone] =
                index == 0 ? boneDuration : math::Min(boneDurations_[bone], boneDuration);
        }
    }

    maxDuration_ = duration_;
    for (const float duration : boneDurations_) {
        maxDuration_ = math::Max(maxDuration_, duration);
    }
}

bool PoseInertializer::IsTeleport(const PoseInertializerFrame& frame,
                                  Span<const Transform3f> local) const noexcept {
    using pose_inertializer::RootBone;
    if (!(frame.teleportDistance > 0.0f) || !newest_.isFilled || newest_.hasBone[RootBone] == 0) {
        return false;
    }

    // UE처럼 컴포넌트가 아니라 root 본의 월드 위치를 본다. 탈것에서 내릴 때처럼 컴포넌트를 옮기며
    // root를 반대로 옮기는 경우는 텔레포트가 아니다.
    const Vec3d now = frame.componentToWorld.TransformPoint(Vec3d(local[RootBone].translation));
    const Vec3d before =
        newest_.componentToWorld.TransformPoint(Vec3d(newest_.local[RootBone].translation));
    const double distance = static_cast<double>(frame.teleportDistance);
    return (now - before).LengthSquared() > distance * distance;
}

bool PoseInertializer::HasJumped(const PoseInertializerFrame& frame, Span<const Transform3f> local,
                                 const CurveSet& curves) const noexcept {
    // 같은 자세를 다시 계산할 때의 반올림보다 크고 눈에 띄지 않을 만큼 작은 차이다. 거리는 cm다.
    constexpr float MaxDistance = 1.0e-2f;
    constexpr float MaxScale = 1.0e-4f;
    constexpr float MaxCurve = 1.0e-4f;
    // 반각의 코사인이다(약 0.16도).
    constexpr float MinHalfCosine = 1.0f - 1.0e-6f;
    for (const uint16 bone : frame.required->Evaluate()) {
        if (newest_.hasBone[bone] == 0) {
            continue;
        }

        const Transform3f& before = newest_.local[bone];
        const Transform3f& now = local[bone];
        const float halfCosine = (before.rotation * now.rotation.Conjugate()).w;
        if ((before.translation - now.translation).LengthSquared() > MaxDistance * MaxDistance ||
            (before.scale - now.scale).LengthSquared() > MaxScale * MaxScale ||
            math::Abs(halfCosine) < MinHalfCosine) {
            return true;
        }
    }

    const auto differs = [&](Name name) noexcept {
        return math::Abs(newest_.curves.Get(name) - curves.Get(name)) > MaxCurve;
    };
    for (const CurveValue& curve : curves.Values()) {
        if (differs(curve.name)) {
            return true;
        }
    }

    for (const CurveValue& curve : newest_.curves.Values()) {
        if (differs(curve.name)) {
            return true;
        }
    }

    return false;
}

PoseInertializer::VectorOffset PoseInertializer::MeasureVector(const Vec3& previous,
                                                               const Vec3& older,
                                                               const Vec3& target,
                                                               float deltaSeconds) noexcept {
    const Vec3 difference = previous - target;
    VectorOffset offset;
    offset.size = difference.Length();
    if (offset.size > pose_inertializer::SmallNumber) {
        offset.direction = difference / offset.size;
        if (deltaSeconds > pose_inertializer::SmallNumber) {
            offset.speed = (offset.size - Dot(older - target, offset.direction)) / deltaSeconds;
        }
    }

    return offset;
}

PoseInertializer::VectorOffset PoseInertializer::MeasureRotation(const Quat& previous,
                                                                 const Quat& older,
                                                                 const Quat& target,
                                                                 float deltaSeconds) noexcept {
    const Quat inverse = target.Conjugate();
    VectorOffset offset;
    (previous * inverse).ToAxisAngle(offset.direction, offset.size);
    if (deltaSeconds > pose_inertializer::SmallNumber &&
        offset.size > pose_inertializer::SmallNumber) {
        const float olderAngle = pose_inertializer::TwistAngle(older * inverse, offset.direction);
        offset.speed = math::UnwindRadians(offset.size - olderAngle) / deltaSeconds;
    }

    return offset;
}

void PoseInertializer::MeasureOffsets(const PoseInertializerFrame& frame,
                                      Span<const Transform3f> local,
                                      const CurveSet& curves) noexcept {
    using pose_inertializer::RootSpace;
    // 기록이 하나뿐이면 같은 pose를 두 번 쓰므로 속도가 0이다.
    const Snapshot& older = older_.isFilled ? older_ : newest_;
    RootSpace space = RootSpace::Component;
    if (frame.attachParent != newest_.attachParent || frame.attachParent != older.attachParent) {
        space = RootSpace::World;
    } else if (frame.attachParent.IsNull() &&
               (pose_inertializer::HasTurned(newest_.componentToWorld, frame.componentToWorld) ||
                pose_inertializer::HasTurned(older.componentToWorld, frame.componentToWorld))) {
        space = RootSpace::WorldRotation;
    }

    for (BoneOffset& offset : bones_) {
        offset.isValid = false;
    }

    const float deltaSeconds = newest_.deltaSeconds;
    for (const uint16 bone : frame.required->Evaluate()) {
        if (newest_.hasBone[bone] == 0 || older.hasBone[bone] == 0) {
            continue;
        }

        Transform3f before = newest_.local[bone];
        Transform3f earlier = older.local[bone];
        if (bone == pose_inertializer::RootBone) {
            before = pose_inertializer::MoveRoot(before, newest_.componentToWorld,
                                                 frame.componentToWorld, space);
            earlier = pose_inertializer::MoveRoot(earlier, older.componentToWorld,
                                                  frame.componentToWorld, space);
        }

        const Transform3f& target = local[bone];
        BoneOffset& offset = bones_[bone];
        offset.isValid = true;
        offset.translation = MeasureVector(before.translation, earlier.translation,
                                           target.translation, deltaSeconds);
        offset.rotation =
            MeasureRotation(before.rotation, earlier.rotation, target.rotation, deltaSeconds);
        offset.scale = MeasureVector(before.scale, earlier.scale, target.scale, deltaSeconds);
    }

    MeasureCurves(older, curves);
}

void PoseInertializer::MeasureCurves(const Snapshot& older, const CurveSet& curves) noexcept {
    curves_.Clear();
    const auto add = [&](Name name) noexcept {
        const float before = newest_.curves.Get(name);
        CurveOffset offset;
        offset.name = name;
        offset.size = before - curves.Get(name);
        if (offset.size == 0.0f) {
            return;
        }

        if (newest_.deltaSeconds > pose_inertializer::SmallNumber) {
            offset.speed = (before - older.curves.Get(name)) / newest_.deltaSeconds;
        }

        // Prepare가 용량을 잡았다.
        (void)curves_.TryPushBack(offset);
    };

    for (const CurveValue& curve : curves.Values()) {
        add(curve.name);
    }

    for (const CurveValue& curve : newest_.curves.Values()) {
        if (!curves.Contains(curve.name)) {
            add(curve.name);
        }
    }
}

void PoseInertializer::AddOffsets(const PoseInertializerFrame& frame, Span<Transform3f> local,
                                  CurveSet& curves) const noexcept {
    const auto evaluate = [&](const VectorOffset& offset, float duration) noexcept {
        return EvaluateInertialOffset(offset.size, offset.speed, elapsed_, duration);
    };

    for (const uint16 bone : frame.required->Evaluate()) {
        const BoneOffset& offset = bones_[bone];
        if (!offset.isValid) {
            continue;
        }

        const float duration = boneDurations_[bone];
        Transform3f& value = local[bone];
        value.translation = value.translation +
                            offset.translation.direction * evaluate(offset.translation, duration);
        value.rotation = animation_runtime_detail::NormalizeOrIdentity(
            Quat::FromUnitAxisAngle(offset.rotation.direction,
                                    evaluate(offset.rotation, duration)) *
            value.rotation);
        value.scale = value.scale + offset.scale.direction * evaluate(offset.scale, duration);
    }

    for (const CurveOffset& offset : curves_) {
        const float left = EvaluateInertialOffset(offset.size, offset.speed, elapsed_, duration_);
        if (left != 0.0f) {
            // Prepare가 용량을 잡았다.
            (void)curves.TrySet(offset.name, curves.Get(offset.name) + left);
        }
    }
}

void PoseInertializer::Record(const PoseInertializerFrame& frame, Span<const Transform3f> local,
                              const CurveSet& curves, float deltaSeconds, Snapshot& out) noexcept {
    for (uint8& hasBone : out.hasBone) {
        hasBone = 0;
    }

    for (const uint16 bone : frame.required->Evaluate()) {
        out.local[bone] = local[bone];
        out.hasBone[bone] = 1;
    }

    // 부르는 쪽이 용량을 잡았다.
    (void)OverrideCurves(out.curves, curves);
    out.componentToWorld = frame.componentToWorld;
    out.attachParent = frame.attachParent;
    out.deltaSeconds = deltaSeconds;
    out.isFilled = true;
}

} // namespace rocks
