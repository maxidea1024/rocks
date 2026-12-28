#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <RenderBase/RenderHandle.h>
#include <RenderData/RenderIds.h>
#include <RenderData/RenderTerrainDesc.h>

#include "MaterialSceneRadiaCommon.h"

// 장면 GT(Radia 지형 — Docs/Design/Renderer 37.5s절 7)다. 장면 RL과 RG의 방에서 바닥 상자를 윗면이
// 같은 평평한 지형으로 바꿔 같은 CPU 답과 견준다. 지형의 카드 캡처, 카드의 깊이를 따라가는 추적과
// 그림자, 전역 거리장의 지형, 화면 probe를 지난다. 끝에는 바닥 위에 작은 지형을 띄워 지형이
// 드리우는 directional 그림자를 본다.
//
// 사용 예:
//   terrainAdd.desc = RadiaTerrainFloor(heightmap, materials, lodToMaterial);
//   ...
//   const radia_test::RadiaShade shade = RadiaTerrainCanopyShade(hit.position, margin);
namespace sandbox {

rocks::render::TerrainRenderDesc
RadiaTerrainFloor(rocks::render::RenderHandle heightmap,
                  rocks::Span<const rocks::render::RenderMaterialId> materials,
                  rocks::Span<const rocks::uint8> lodToMaterial) noexcept;

// 바닥 위에 뜬 지형이다. 그림자는 상자의 그림자와 겹치지 않는 바닥에 진다.
rocks::render::TerrainRenderDesc
RadiaTerrainCanopy(rocks::render::RenderHandle heightmap,
                   rocks::Span<const rocks::render::RenderMaterialId> materials,
                   rocks::Span<const rocks::uint8> lodToMaterial) noexcept;

// 떠 있는 지형이 position에 드리우는 해의 그림자다. 경계에서 margin(cm) 안이면 Unknown이다.
radia_test::RadiaShade RadiaTerrainCanopyShade(const rocks::Vec3d& position,
                                               double margin) noexcept;

// 광선이 distance(cm) 안에서 떠 있는 지형이나 그 둘레의 margin(cm)을 지나는가다.
bool CrossesRadiaTerrainCanopy(const rocks::Vec3d& start, const rocks::Vec3d& direction,
                               double distance, double margin) noexcept;

} // namespace sandbox
