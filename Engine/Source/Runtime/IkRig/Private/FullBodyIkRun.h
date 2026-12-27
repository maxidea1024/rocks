#pragma once

#include "FullBodyIkBody.h"
#include "FullBodyIkJoint.h"
#include "FullBodyIkPin.h"
#include "FullBodyIkTarget.h"

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>
#include <IkRig/FullBodyIkSettings.h>

namespace rocks {

// 전신 풀이 한 번이다(Docs/Design/IkRig 4.3절 — UE FPBIKSolver::UpdateBodies). 막대와 핀은 입력
// pose의 자리로 채워져 있어야 한다. 끝나면 막대에 푼 자리가 있다. 할당하지 않는다.
class FullBodyIkRun {
public:
    // joints와 bodies, targets와 pins는 서로 같은 차례다. order는 맨 위 본을 뺀 막대를 끝에서
    // 뿌리로 늘어놓은 것이다.
    FullBodyIkRun(const FullBodyIkSettings& settings, Span<const FullBodyIkJoint> joints,
                  Span<const uint32> order, Span<const FullBodyIkTarget> targets,
                  Span<FullBodyIkBody> bodies, Span<FullBodyIkPin> pins) noexcept;

    // points와 movedPoints는 목표의 수보다 짧지 않은 빈 자리다.
    void Solve(Span<Vec3d> points, Span<Vec3d> movedPoints) noexcept;

private:
    // 풀기 전에 막대를 목표에 가깝게 놓는다(FullBodyIkRunStart.cpp).
    void MoveWithGoals(Span<Vec3d> points, Span<Vec3d> movedPoints) noexcept;
    void BendTowardPreferredAngles(const FullBodyIkTarget& target,
                                   const FullBodyIkPin& pin) noexcept;
    void PullChain(const FullBodyIkTarget& target, const FullBodyIkPin& pin) noexcept;

    // 제약을 되풀이해 고친다(FullBodyIkRunSolve.cpp).
    void SolvePasses(int32 count) noexcept;
    void SolvePin(const FullBodyIkTarget& target, const FullBodyIkPin& pin) noexcept;
    void SolveJoint(usize body) noexcept;
    // isExact면 자식 막대만 돌려 정확히 맞춘다. 아니면 두 막대가 나누어 돈다.
    void LimitJoint(usize body, bool isExact) noexcept;
    // 부모만 따라 돌았을 때의 회전 rest에서 잰 각을 축마다 범위 안으로 돌려놓는다.
    void LimitAxesTogether(usize body, const Quatd& rest) noexcept;
    void LimitAxesExactly(usize body, const Quatd& rest) noexcept;
    void AlignAxes(usize body, const Vec3d& parentAxis, const Vec3d& childAxis,
                   bool isExact) noexcept;
    // 자식 막대를 옮겨 관절이 벌어진 것을 amount만큼 되돌린다.
    void CloseJoints(double amount) noexcept;

    // 옮길 수 없는 막대인지 본다. 뻣뻣한 것은 보지 않는다.
    bool IsFixed(usize body) const noexcept;
    bool CanMove(usize body) const noexcept;
    bool CanTurn(usize body) const noexcept;
    void Move(usize body, const Vec3d& change) noexcept;
    // 막대의 가운데에서 offset만큼 떨어진 곳을 push만큼 밀어 돌린다.
    void Push(usize body, const Vec3d& push, const Vec3d& offset) noexcept;
    // turn은 축에 각을 곱한 것이다. 한 번에 maxAngle보다 많이 돌지 않는다.
    void Turn(usize body, const Vec3d& turn) noexcept;

    const FullBodyIkSettings& settings_;
    Span<const FullBodyIkJoint> joints_;
    Span<const uint32> order_;
    Span<const FullBodyIkTarget> targets_;
    Span<FullBodyIkBody> bodies_;
    Span<FullBodyIkPin> pins_;
    double maxAngle_ = 0.0;
    double overRelaxation_ = 1.0;
};

} // namespace rocks
