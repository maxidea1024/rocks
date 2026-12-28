#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <IkRig/IkSolver.h>
#include <IkRig/PoleIkSettings.h>

namespace rocks {

// 놓인 사슬을 처음과 끝을 잇는 선 둘레로 돌려 무릎이 목표를 보게 한다(Docs/Design/IkRig 3.4절 —
// UE FIKRigPoleSolver).
class ROCKS_IKRIG_API PoleIkSolver final : public IkSolver {
public:
    PoleIkSolver(const PoleIkSettings& settings, Allocator& allocator) noexcept
        : settings_(settings), chain_(allocator) {
    }

    Result<bool> Bind(const IkBindContext& context, IkBindReport& report) noexcept override;
    Result<UniquePtr<IkSolverWork>> CreateWork(Allocator& allocator) const noexcept override;
    Result<UniquePtr<IkSolver>> CloneUnbound(Allocator& allocator) const noexcept override;
    IkSolveOutcome Solve(const IkSolveInput& input, IkPose& pose,
                         IkSolverWork& work) const noexcept override;

private:
    PoleIkSettings settings_;
    Array<uint32> chain_;
    usize goal_ = 0;
};

} // namespace rocks
