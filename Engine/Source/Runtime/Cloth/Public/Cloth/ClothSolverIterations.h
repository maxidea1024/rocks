#pragma once

#include <Base/Types.h>

// solver 반복 설정이다(Docs/Design/ClothSimulation 13.6.2절 — UE solver 설정 NumIterations·
// MaxNumIterations·NumSubsteps). 첫 AddCloth가 그 천의 공유 설정 값으로 정하고, interactor가
// ClothSolver::SetIterations로 바꾼다. 값은 검사하지 않고 Step이 쓸 때 자른다(9.2.5절 — 반복은
// [1, max(최대, 1)], substep은 max(값, 1)).
//
// 사용 예:
//   ClothSolverIterations iterations = solver.Iterations();
//   iterations.subdivisionCount = 2;
//   solver.SetIterations(iterations);  // 다음 진행 Step부터
namespace rocks {

struct ClothSolverIterations {
    // 반복 수·최대 반복 수·substep 수다(UE 기본 1·10·1 — ChaosClothingSimulationSolver.cpp:98–102).
    int32 iterationCount = 1;
    int32 maxIterationCount = 10;
    int32 subdivisionCount = 1;
};

} // namespace rocks
