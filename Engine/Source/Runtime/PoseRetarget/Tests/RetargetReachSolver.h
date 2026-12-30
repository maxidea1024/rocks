#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <IkRig/IkSolver.h>

namespace rocks::retarget_test {

// ReachSolver가 할 일과, 본 것이다. 한 스레드에서만 쓴다.
struct ReachLog {
    // Bind가 줄 답이다. 거짓이면 까닭 ChainTooShort를 적고 쉰다.
    bool binds = true;
    // 참이면 Solve가 옮기지 않고 결과를 버렸다고 답한다.
    bool rejects = false;
    // 참이면 목표마다 처음 본 자리를 기억해 계속 거기로 옮긴다. Forget이 지운다.
    bool holds = false;

    uint32 solves = 0;
    uint32 forgets = 0;
    // 마지막 Solve가 본 것이다.
    uint32 enabledGoals = 0;
    bool updatesMemory = false;
    // 마지막 Bind가 본 뼈대의 1번 본의 자리다.
    Vec3d referencePelvis = Vec3d::Zero();
};

// 켜진 목표마다 그 본을 목표의 자리와 회전으로 바로 옮기는 솔버다. 풀이의 결과가 곧 목표라, 목표를
// 만드는 식을 결과에서 확인할 수 있다. log는 솔버보다 오래 살아야 한다.
class ReachSolver final : public IkSolver {
public:
    static constexpr usize MaxGoals = 16;

    explicit ReachSolver(ReachLog& log) noexcept : log_(log) {
    }

    Result<bool> Bind(const IkBindContext& context, IkBindReport& report) noexcept override;
    Result<UniquePtr<IkSolverWork>> CreateWork(Allocator& allocator) const noexcept override;
    Result<UniquePtr<IkSolver>> CloneUnbound(Allocator& allocator) const noexcept override;
    IkSolveOutcome Solve(const IkSolveInput& input, IkPose& pose,
                         IkSolverWork& work) const noexcept override;

private:
    ReachLog& log_;
    uint32 bones_[MaxGoals]{};
};

} // namespace rocks::retarget_test
