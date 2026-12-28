#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <DynamicMeshFramework/DynamicMeshSimpleCollision.h>
#include <World/Physics/BodyShapeElement.h>

namespace rocks::detail {

// 물리가 받아들일 형상들이면 성공이다. 오류: 형상이 너무 많으면 CapacityExceeded, 쓸 수 없는 형상이
// 있으면 InvalidArgument.
Result<void> CheckSimpleShapes(const DynamicMeshSimpleCollision& shapes) noexcept;

// 물리에 넣을 수 있는 형상이 하나라도 있는지다.
bool HasUsableShape(const DynamicMeshSimpleCollision& shapes) noexcept;

// to를 from의 사본으로 바꾼다. 실패하면 to는 그대로다. 오류: 할당 실패.
Result<void> CopySimpleShapes(const DynamicMeshSimpleCollision& from,
                              DynamicMeshSimpleCollision& to) noexcept;

// 쓸 수 있는 형상을 구, 상자, 캡슐, 테이퍼드 캡슐, 원기둥, 볼록체의 차례로 out에 더한다. 쓸 수 없는
// 형상은 빼고 그 수를 준다(읽어 온 값). 오류: 할당 실패.
Result<usize> AppendSimpleShapes(const DynamicMeshSimpleCollision& shapes,
                                 Array<BodyShapeElement>& out) noexcept;

} // namespace rocks::detail
