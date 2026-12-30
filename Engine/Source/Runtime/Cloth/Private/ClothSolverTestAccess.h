#pragma once

#include <Core/Assert.h>
#include <Cloth/ClothSolver.h>

#include "ClothSolverState.h"

namespace rocks {

// 시험이 ClothSolver 내부 상태를 읽는 통로다. 엔진 코드는 쓰지 않는다. 상태는 첫 AddCloth가
// 만든다 — 그 전에 부르면 계약 위반이다.
struct ClothSolverTestAccess {
    static const ClothSolverState& State(const ClothSolver& solver) noexcept {
        ROCKS_ASSERT(solver.state_);
        return *solver.state_;
    }
};

} // namespace rocks
