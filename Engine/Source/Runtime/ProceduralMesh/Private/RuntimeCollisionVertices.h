#pragma once

#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <ProceduralMesh/RuntimeCollisionShape.h>

namespace rocks::detail {

// 삼각형 메시의 정점만 바꾼 사본이다. 나머지 원소는 나눠 쓴다. shape에 삼각형이 있고 정점 수가
// 같아야 한다. 오류: 할당 실패.
Result<SharedPtr<RuntimeCollisionShape>> WithVertices(const RuntimeCollisionShape& shape,
                                                      Span<const Vec3d> vertices,
                                                      Allocator& allocator) noexcept;

} // namespace rocks::detail
