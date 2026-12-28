#pragma once

#include "BakeGridGeometry.h"

#include <Core/Containers/Array.h>
#include <Core/Result.h>

namespace rocks::bake_surface {

// geometry의 삼각형이 쓰는 정점 번호를 오름차순으로 겹치지 않게 out에 모은다(정점 평가 —
// Docs/Design/Ignis 14.9.5절). vertexCount는 메시 정점 수다(uvs는 읽지 않는다). 오류: 할당 실패,
// 삼각형 범위나 정점 번호가 밖이면 InvalidArgument.
ROCKS_IGNIS_API Result<void> CollectBakeSurfaceVertices(const BakeGridGeometry& geometry,
                                                        uint32 vertexCount,
                                                        Array<uint32>& out) noexcept;

} // namespace rocks::bake_surface
