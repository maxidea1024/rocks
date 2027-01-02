#pragma once

#include <Core/Result.h>

namespace rocks {

class DynamicMesh;

// 민 면 moved에 원래 면의 사본 original을 붙여 껍질을 만든다(UE FMeshOffsetBaseOp의 bCreateShell).
// 둘은 번호가 같고 도는 방향이 서로 반대다. weld면 경계를 붙이고, 아니면 띠로 잇는다. 실패하면
// moved는 반쯤 고친 채일 수 있다. 법선은 부르는 쪽이 다시 센다. 오류: allocator 오류,
// CapacityExceeded.
Result<void> CloseMeshShell(DynamicMesh& moved, const DynamicMesh& original, bool weld) noexcept;

} // namespace rocks
