#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Move.h>
#include <IkRig/IkSolver.h>
#include <IkRig/StretchLimbIkSettings.h>

namespace rocks {

class StretchLimbIkWork;

// 사슬을 늘이거나 접어 끝을 목표에 닿게 한다(Docs/Design/IkRig 3.3절 — UE
// FIKRigStretchLimbSolver).
class ROCKS_IKRIG_API StretchLimbIkSolver final : public IkSolver {
public:
    StretchLimbIkSolver(StretchLimbIkSettings&& settings, Allocator& allocator) noexcept
        : settings_(Move(settings)), chain_(allocator), alongChain_(allocator), squash_(allocator) {
    }

    Result<bool> Bind(const IkBindContext& context, IkBindReport& report) noexcept override;
    Result<UniquePtr<IkSolverWork>> CreateWork(Allocator& allocator) const noexcept override;
    Result<UniquePtr<IkSolver>> CloneUnbound(Allocator& allocator) const noexcept override;
    IkSolveOutcome Solve(const IkSolveInput& input, IkPose& pose,
                         IkSolverWork& work) const noexcept override;

private:
    // 본 하나를 미는 방향이다. 정하지 않았으면 굽은 쪽으로 민다.
    struct SquashDirection {
        Vec3d local = Vec3d::Zero();
        bool isSet = false;
    };

    // 끝 본이 start에서 pole만큼 떨어지게 모든 본을 자기 몫만큼 옮긴다.
    void ShiftAlong(StretchLimbIkWork& work, const Vec3d& pole) const noexcept;

    // 기준 pose보다 접힌 만큼 가운데 본들을 바깥으로 민다. restLength는 지금 pose의 뼈 길이 합이다.
    void Squash(StretchLimbIkWork& work, double restLength) const noexcept;

    // 접어야 하는데 거의 곧은 사슬을 조금 굽힌다. 늘이지 않을 때만 쓴다.
    void BendStraight(StretchLimbIkWork& work, const Vec3d& pole, double restLength) const noexcept;

    // 뼈의 길이를 맞춘다. 끝은 되도록 end에 둔다.
    void RestoreLengths(StretchLimbIkWork& work, const Vec3d& end) const noexcept;

    StretchLimbIkSettings settings_;
    Array<uint32> chain_;
    // 기준 pose에서 본이 처음과 끝을 잇는 선의 어디쯤인지다(처음 0, 끝 1).
    Array<double> alongChain_;
    Array<SquashDirection> squash_;
    // 기준 pose에서 처음과 끝 사이 거리의 제곱이다.
    double referenceLengthSquared_ = 0.0;
    // 기준 pose에서 사슬의 뼈 길이를 더한 값이다. 크기를 바꾼 뼈대와 견줄 때 쓴다.
    double referenceReach_ = 0.0;
    usize goal_ = 0;
};

} // namespace rocks
