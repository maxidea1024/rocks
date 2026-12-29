#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <PoseRetarget/SpeedPlantGoalStepSettings.h>
#include <PoseRetarget/StrideWarpGoalStepSettings.h>

// UE 5.8의 보폭, 발 고정, 바닥 op의 식을 옮긴 시험용 함수다(Docs/Design/PoseRetarget 5.6절). 우리
// 코드를 부르지 않는다. 1.5절에서 고친 것은 고친 대로 적고, 그 자리에 표시한다.
namespace rocks::retarget_test {

// UE FStrideWarpGoalData와, 그 목표의 지금 자리다.
struct UeStrideGoal {
    Vec3d start;
    Vec3d position;
    double alpha = 1.0;
};

// 방향을 구한 결과다.
struct UeStrideBody {
    Vec3d startCenter;
    Vec3d center;
    Quatd rotation;
};

// EWarpingDirectionSource::Goals. PointsToRotation.h의 GetRotationFromDeformedPoints를 부른다.
UeStrideBody FindStrideBodyFromGoals(Span<const UeStrideGoal> goals) noexcept;

// EWarpingDirectionSource::Chain. forward는 Settings.ForwardDirection의 축이다. 본이 하나일 때
// 거꾸로 쓴 회전은 고쳤다.
UeStrideBody FindStrideBodyFromChain(Span<const Transform3d> start, Span<const Transform3d> now,
                                     const Vec3d& forward) noexcept;

// FIKRetargetStrideWarpingOp::Run의 뒷부분이다. 옆으로 미는 거리에 곱하는 값은 ±1로 고쳤다.
Vec3d WarpStrideLikeUe(const UeStrideGoal& goal, const UeStrideBody& body, const Vec3d& forward,
                       const StrideWarpGoalStepSettings& settings) noexcept;

// FSpeedPlantingGoalState다. 고정한 동안 목표의 속도를 0으로 보는 것만 고쳤다.
struct UePlantState {
    Vec3d Update(const Vec3d& goal, double speed, double deltaSeconds, double alpha,
                 const SpeedPlantGoalStepSettings& settings) noexcept;

    Vec3d springVelocity = Vec3d::Zero();
    Vec3d current = Vec3d::Zero();
    Vec3d lastTarget = Vec3d::Zero();
    Vec3d plant = Vec3d::Zero();
    double accelerationTimer = 0.0;
    bool isPlanted = false;
    bool wasReset = true;
    bool isTracking = true;
};

// FToeConstraint::CalcToeCorrectionAngle.
double ToeAngleLikeUe(const Vec3d& start, const Vec3d& end, const Vec3d& pitchAxis) noexcept;

// FOneEuroScalarFilter다.
struct UeOneEuro {
    double Update(double value, double deltaTime, double cutoffFrequency, double responsiveness,
                  double velocityCutoffFrequency) noexcept;

    double previous = 0.0;
    double previousRaw = 0.0;
    double previousDerivative = 0.0;
    bool isFirstRun = true;
};

} // namespace rocks::retarget_test
