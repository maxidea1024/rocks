// 바닥을 따라 움직이는 식생의 계산(Docs/Design/Foliage 12.4절). UE의 식은
// InstancedFoliage.cpp의 MoveInstancesForMovedComponent에 있다.
#include "FoliageBaseMotion.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Placement/FoliageGroundAlign.h"

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>

namespace rocks {

namespace {

constexpr double FoliageSmallestBaseScale = 1.0e-4;
// 축마다의 배율 비가 이만큼까지 달라도 같은 것으로 본다.
constexpr double FoliageBaseScaleTolerance = 1.0e-4;

bool IsFoliageBaseScaleUsable(const Vec3d& scale) noexcept {
    return scale.IsFinite() && math::Abs(scale.x) >= FoliageSmallestBaseScale &&
           math::Abs(scale.y) >= FoliageSmallestBaseScale &&
           math::Abs(scale.z) >= FoliageSmallestBaseScale;
}

// 모든 축이 같은 양수만큼 커졌는지다. 그러면 면의 기울기가 그대로다.
bool KeepsFoliageBaseSlope(const Vec3d& before, const Vec3d& after) noexcept {
    const Vec3d ratio(after.x / before.x, after.y / before.y, after.z / before.z);
    const double limit = math::Abs(ratio.x) * FoliageBaseScaleTolerance;
    return ratio.x > 0.0 && math::Abs(ratio.y - ratio.x) <= limit &&
           math::Abs(ratio.z - ratio.x) <= limit;
}

// 바닥의 법선 normal이 바닥과 함께 옮겨진 것이다(역전치). 둘 다 월드의 단위 벡터다.
Vec3d MovedFoliageNormal(const Vec3d& normal, const Transform& before,
                         const Transform& after) noexcept {
    const Vec3d onBase = before.rotation.UnrotateVector(normal);
    const Vec3d scaled(onBase.x * before.scale.x / after.scale.x,
                       onBase.y * before.scale.y / after.scale.y,
                       onBase.z * before.scale.z / after.scale.z);
    const Vec3d moved = after.rotation.RotateVector(scaled);
    const double length = moved.Length();
    return length > 0.0 ? moved * (1.0 / length) : normal;
}

// from을 to로 돌리는 가장 짧은 회전이다. 둘 다 단위 벡터다.
Quatd ShortestFoliageTurn(const Vec3d& from, const Vec3d& to) noexcept {
    const double along = Dot(from, to);
    Vec3d axis = Cross(from, to);
    double w = 1.0 + along;
    if (w < 1.0e-9) {
        // 서로 반대라 어느 축이든 된다.
        axis = math::Abs(from.x) < 0.9 ? Cross(from, Vec3d(1.0, 0.0, 0.0))
                                       : Cross(from, Vec3d(0.0, 1.0, 0.0));
        w = 0.0;
    }

    auto turn = Quatd(axis.x, axis.y, axis.z, w).TryNormalize();
    return turn ? turn.Value() : Quatd::Identity();
}

} // namespace

bool CanMoveWithFoliageBase(const Transform& before, const Transform& after) noexcept {
    return before.IsValid() && after.IsValid() && IsFoliageBaseScaleUsable(before.scale) &&
           IsFoliageBaseScaleUsable(after.scale);
}

Result<FoliageInstance> MovedWithFoliageBase(const FoliageInstance& instance, const Transform& cell,
                                             const Transform& before,
                                             const Transform& after) noexcept {
    using Out = Result<FoliageInstance>;
    const double raised = static_cast<double>(instance.zOffset);
    const Transform pose(Quatd(instance.rotation), Vec3d(instance.position), Vec3d(instance.scale));
    const Vec3d foot = cell.TransformPoint(pose.TransformPoint(Vec3d(0.0, 0.0, -raised)));
    // 두 변환을 하나로 합치지 않는다. 축마다 다른 배율과 회전이 함께 있으면 합친 것을 나타낼 수
    // 없다.
    auto onBase = before.TryInverseTransformPoint(foot);
    auto moved = onBase ? cell.TryInverseTransformPoint(after.TransformPoint(onBase.Value()))
                        : Result<Vec3d>::Failure(onBase.Error());
    if (!moved) {
        return Out::Failure(moved.Error());
    }

    FoliageInstance now = instance;
    const bool isAligned = (instance.flags & FoliageInstance::AlignToNormal) != 0;
    const bool keepsSlope = !isAligned || KeepsFoliageBaseSlope(before.scale, after.scale);
    // 돌지 않았으면 회전은 계산하지 않는다. 다녀오면 끝자리가 달라진다.
    if (!keepsSlope || !(before.rotation == after.rotation)) {
        const Quatd turn = after.rotation * before.rotation.Conjugate();
        const Quatd was = cell.rotation * Quatd(instance.rotation);
        const Quatd wasUpright = cell.rotation * Quatd(instance.preAlignRotation);
        Quatd next = turn * was;
        Quatd upright = turn * wasUpright;
        if (isAligned) {
            // 맞춘 법선은 저장하지 않으므로 두 회전에서 구한다.
            // 저장한 회전은 float이라 길이가 1에서 조금 벗어나 있다. 그대로 쓰면 정반대로 뒤집힌
            // 법선을 알아보지 못한다.
            auto align = (was * wasUpright.Conjugate()).TryNormalize();
            if (!align) {
                return Out::Failure(align.Error());
            }

            const Vec3d normal = align.Value().GetUpVector();
            const Vec3d turned = turn.RotateVector(normal);
            const Vec3d wanted = keepsSlope ? turned : MovedFoliageNormal(normal, before, after);
            next = keepsSlope ? next : ShortestFoliageTurn(turned, wanted) * next;
            upright = FoliageNormalRotation(wanted).Conjugate() * next;
        }

        auto rotation = (cell.rotation.Conjugate() * next).TryNormalize();
        auto preAlign = (cell.rotation.Conjugate() * upright).TryNormalize();
        if (!rotation || !preAlign) {
            return Out::Failure(!rotation ? rotation.Error() : preAlign.Error());
        }

        now.rotation = Quaternion<float>(rotation.Value());
        now.preAlignRotation = Quaternion<float>(preAlign.Value());
    }

    const Transform ground(Quatd(now.rotation), moved.Value(), Vec3d(now.scale));
    now.position = Vector3<float>(ground.TransformPoint(Vec3d(0.0, 0.0, raised)));
    auto valid = now.Validate(NumericLimits<usize>::Max(), NumericLimits<usize>::Max());
    return valid ? Out::Success(now) : Out::Failure(valid.Error());
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
