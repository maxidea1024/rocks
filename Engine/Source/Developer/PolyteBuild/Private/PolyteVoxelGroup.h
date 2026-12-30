#pragma once

#include "PolyteGroupReduction.h"

// 묶음 하나를 voxel cluster로 줄인다(Docs/Design/Polyte 10.3.1절).
namespace rocks::polyte_build {

// 삼각형으로 줄인 오차 limit보다 작은 voxel로 묶음을 담을 수 있으면 out을 그 결과로 바꾸고 참이다.
// 아니면 out은 그대로다. 임시 메모리는 out의 할당기에서 받는다. 오류: 할당 실패, 한 cluster에
// 섹션이 지나치게 많음(Unsupported, issue가 TooManyMaterials).
Result<bool> VoxelizeGroup(const GroupReductionInput& input, float limit,
                           GroupReduction& out) noexcept;

} // namespace rocks::polyte_build
