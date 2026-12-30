#pragma once

#include <Core/Containers/Span.h>

#include "MaterialScenePathTranslucency.h"
#include "MaterialSceneRadiaCommon.h"

// 장면 PA의 셰이딩 모델(Docs/Design/RayScene 12.8절)이다. 크기가 없는 방향광 하나로 모델마다 판
// 하나를 비추고, 같은 장면을 Raster로도 그려 판마다 견준다. 두 렌더러가 같은 BRDF를 쓰고 다른 빛이
// 없으므로 색이 같아야 한다.
namespace sandbox {

bool PathSceneShowsModels(PathTracingSceneContent content) noexcept;

// 판은 서로 가리지도 비추지도 않는다.
rocks::Span<const PathTranslucencyBox> PathModelPlates(PathTracingSceneContent content) noexcept;

rocks::render::RenderLightDesc PathModelLight() noexcept;

// 픽셀 필터가 닿는 자리가 모두 상자의 윗면인가다.
bool PathSeesOnlyTop(const PathTranslucencyBox& box, const radia_test::RadiaCameraRays& rays,
                     const rocks::Vec3d& start, rocks::uint32 column, rocks::uint32 row) noexcept;

void CheckPathModels(PathTracingSceneContent content, const PathTracingSceneReadback& run,
                     PathTracingSceneCheckFn check) noexcept;

} // namespace sandbox
