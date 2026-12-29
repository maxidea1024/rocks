#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <IkRig/IkSolver.h>
#include <IkRig/LimbIkSettings.h>

namespace rocks {

// 사슬의 끝을 목표에 닿게 한다(Docs/Design/IkRig 3.2절 — UE FIKRigLimbSolver).
class ROCKS_IKRIG_API LimbIkSolver final : public IkSolver {
public:
    LimbIkSolver(const LimbIkSettings& settings, Allocator& allocator) noexcept
        : settings_(settings), chain_(allocator) {
    }

    Result<bool> Bind(const IkBindContext& context, IkBindReport& report) noexcept override;
    Result<UniquePtr<IkSolverWork>> CreateWork(Allocator& allocator) const noexcept override;
    Result<UniquePtr<IkSolver>> CloneUnbound(Allocator& allocator) const noexcept override;
    IkSolveOutcome Solve(const IkSolveInput& input, IkPose& pose,
                         IkSolverWork& work) const noexcept override;

private:
    LimbIkSettings settings_;
    Array<uint32> chain_;
    usize goal_ = 0;
};

} // namespace rocks
