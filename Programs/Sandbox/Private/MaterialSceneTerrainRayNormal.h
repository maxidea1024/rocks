#pragma once

#include "MaterialSceneTerrainRay.h"
#include "TerrainRayReference.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>

namespace sandbox {

// 히트에서 평가한 셰이딩 법선(TerrainRaySceneSurface)을, CPU가 광선의
// 퍼짐(Docs/Design/RayScene 8.3.3절)으로 mip을 골라 heightmap에서 읽은 법선과 견준다. reference는
// LOD 0이다. mip 0이 아닌 픽셀이 너무 적어도 거짓이다. 견준 수와 뺀 수를
// 늘 출력한다.
//
// otherMips는 픽셀마다 하나다. 래스터가 화면 미분으로 고르는 mip이 광선의 것과 다르면 1이다.
// heightmap의 샘플러는 mip 사이를 섞지 않아 그런 픽셀은 래스터와 견줄 수 없다. 그런 픽셀이 너무
// 많아도 거짓이다.
bool SameTerrainShadingNormals(const TerrainRaySceneReadback& run,
                               const TerrainRayReference& reference,
                               rocks::Array<rocks::uint8>& otherMips) noexcept;

} // namespace sandbox
