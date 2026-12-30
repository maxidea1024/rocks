#include "FullBodyIkModel.h"

#include <Base/InitializerList.h>
#include <Core/Algorithms.h>
#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>

namespace rocks {

namespace {

// 보통 10까지 쓴다. 이보다 크면 1 m 길이의 막대도 움직일 수 없는 것이 된다.
constexpr float MaximumMassMultiplier = 100.0f;
constexpr float MaximumTurnPerStep = 45.0f;
constexpr float MaximumOverRelaxation = 2.0f;
constexpr float MaximumLimitAngle = 180.0f;
// 범위의 폭이 이보다 좁으면 막힌 축으로 본다(도).
constexpr float NarrowestLimit = 2.0f;
FullBodyIkAxis BoundAxis(const FullBodyIkLimit& limit) noexcept {
    const float minimum = math::Clamp(limit.minimum, -MaximumLimitAngle, 0.0f);
    const float maximum = math::Clamp(limit.maximum, 0.0f, MaximumLimitAngle);
    FullBodyIkAxis axis;
    axis.isLocked =
        limit.mode == FullBodyIkLimitMode::Locked ||
        (limit.mode == FullBodyIkLimitMode::Limited && maximum - minimum < NarrowestLimit);
    axis.isLimited = limit.mode == FullBodyIkLimitMode::Limited && !axis.isLocked;
    axis.minimum = math::DegreesToRadians(static_cast<double>(minimum));
    axis.maximum = math::DegreesToRadians(static_cast<double>(maximum));
    return axis;
}

// 막힌 축이 하나뿐이면 그 축의 범위를 0으로 한다. 경첩과 고정은 막힌 축이 둘 이상일 때다.
void LimitLoneLock(FullBodyIkJoint& joint) noexcept {
    FullBodyIkAxis* locked = nullptr;
    for (FullBodyIkAxis* axis : {&joint.x, &joint.y, &joint.z}) {
        if (!axis->isLocked) {
            continue;
        }

        if (locked != nullptr) {
            return;
        }

        locked = axis;
    }

    if (locked != nullptr) {
        *locked = {};
        locked->isLimited = true;
    }
}

float ClampUnit(float value) noexcept {
    return math::Clamp(value, 0.0f, 1.0f);
}

Vec3 ClampUnit(const Vec3& value) noexcept {
    return Vec3(ClampUnit(value.x), ClampUnit(value.y), ClampUnit(value.z));
}

} // namespace

usize BuildFullBodyModel(Span<const int32> parents, Span<FullBodyIkTarget> targets,
                         Span<FullBodyIkJoint> joints, Span<uint32> order,
                         Span<int32> bodyOf) noexcept {
    // 막대가 있어야 하지만 아직 번호가 없는 노드다.
    constexpr int32 None = -1;
    constexpr int32 Wanted = -2;
    const usize nodeCount = parents.Size();
    ROCKS_ASSERT(nodeCount != 0 && joints.Size() >= nodeCount && order.Size() + 1 >= nodeCount &&
                 bodyOf.Size() == nodeCount);
    for (int32& body : bodyOf) {
        body = None;
    }

    bodyOf[0] = Wanted;
    for (usize node = 1; node < nodeCount; ++node) {
        ROCKS_ASSERT(parents[node] >= 0 && static_cast<usize>(parents[node]) < node);
        bodyOf[static_cast<usize>(parents[node])] = Wanted;
    }

    usize count = 0;
    for (usize node = 0; node < nodeCount; ++node) {
        if (bodyOf[node] != Wanted) {
            continue;
        }

        FullBodyIkJoint joint;
        joint.node = static_cast<uint32>(node);
        if (node != 0) {
            joint.parent = bodyOf[static_cast<usize>(parents[node])];
            joint.depth = joints[static_cast<usize>(joint.parent)].depth + 1;
            order[count - 1] = static_cast<uint32>(count);
        }

        bodyOf[node] = static_cast<int32>(count);
        joints[count] = joint;
        ++count;
    }

    algo::Sort(order.Left(count - 1), [&](uint32 left, uint32 right) noexcept {
        return joints[left].depth != joints[right].depth ? joints[left].depth > joints[right].depth
                                                         : left < right;
    });
    for (FullBodyIkTarget& target : targets) {
        ROCKS_ASSERT(target.node < nodeCount);
        target.ownBody = bodyOf[target.node];
        target.body = target.node == 0
                          ? 0
                          : static_cast<usize>(bodyOf[static_cast<usize>(parents[target.node])]);
    }

    return count;
}

void ReadJointSettings(const FullBodyIkBone& settings, FullBodyIkJoint& joint) noexcept {
    joint.rotationStiffness = static_cast<double>(ClampUnit(settings.rotationStiffness));
    joint.positionStiffness = static_cast<double>(ClampUnit(settings.positionStiffness));
    joint.x = BoundAxis(settings.limitX);
    joint.y = BoundAxis(settings.limitY);
    joint.z = BoundAxis(settings.limitZ);
    LimitLoneLock(joint);
    joint.usesPreferredAngles = settings.usesPreferredAngles;
    joint.preferredAngles = Rotator<double>(static_cast<double>(settings.preferredAngles.y),
                                            static_cast<double>(settings.preferredAngles.z),
                                            static_cast<double>(settings.preferredAngles.x));
}

void ReadTargetSettings(const FullBodyIkGoal& settings, FullBodyIkTarget& target) noexcept {
    target.chainDepth = math::Max(settings.chainDepth, 0);
    target.strengthAlpha = static_cast<double>(ClampUnit(settings.strengthAlpha));
    target.pullChainAlpha = static_cast<double>(ClampUnit(settings.pullChainAlpha));
    target.pinRotation = static_cast<double>(ClampUnit(settings.pinRotation));
}

FullBodyIkTuning TuningOf(const FullBodyIkSettings& settings) noexcept {
    return {.iterations = settings.iterations,
            .subIterations = settings.subIterations,
            .massMultiplier = settings.massMultiplier,
            .allowsStretch = settings.allowsStretch,
            .rootBehavior = settings.rootBehavior,
            .rootPrePull = settings.rootPrePull,
            .pullChainAlpha = settings.pullChainAlpha,
            .maxAngle = settings.maxAngle,
            .overRelaxation = settings.overRelaxation};
}

FullBodyIkTuning ClampTuning(const FullBodyIkTuning& tuning) noexcept {
    FullBodyIkTuning clamped = tuning;
    clamped.iterations = math::Clamp(tuning.iterations, 0, FullBodyIkTuning::MaxIterations);
    clamped.subIterations = math::Clamp(tuning.subIterations, 0, FullBodyIkTuning::MaxIterations);
    clamped.massMultiplier = math::Clamp(tuning.massMultiplier, 0.0f, MaximumMassMultiplier);
    clamped.pullChainAlpha = ClampUnit(tuning.pullChainAlpha);
    clamped.maxAngle = math::Clamp(tuning.maxAngle, 0.0f, MaximumTurnPerStep);
    clamped.overRelaxation = math::Clamp(tuning.overRelaxation, 1.0f, MaximumOverRelaxation);
    FullBodyIkRootPrePull& pull = clamped.rootPrePull;
    pull.positionAlpha = ClampUnit(pull.positionAlpha);
    pull.rotationAlpha = ClampUnit(pull.rotationAlpha);
    pull.positionAxisAlpha = ClampUnit(pull.positionAxisAlpha);
    pull.rotationAxisAlpha = ClampUnit(pull.rotationAxisAlpha);
    return clamped;
}

} // namespace rocks
