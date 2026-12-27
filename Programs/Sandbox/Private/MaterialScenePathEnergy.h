#pragma once

#include <Core/Containers/Span.h>

#include "MaterialScenePathTranslucency.h"

// 장면 PA의 에너지(Docs/Design/RayScene 12.8절)다. 거친 흰 금속, 흰 확산, 흡수하지 않는 거친 유리의
// 판을 고른 하늘 안에 둔다. 켜면 모두 하늘과 같은 밝기이고, 끄면 미세면 사이에서 잃은 만큼 어둡다.
namespace sandbox {

bool PathSceneShowsEnergy(PathTracingSceneContent content) noexcept;

rocks::Span<const PathTranslucencyBox> PathEnergyPlates() noexcept;

void CheckPathEnergy(PathTracingSceneContent content, const PathTracingSceneReadback& run,
                     PathTracingSceneCheckFn check) noexcept;

} // namespace sandbox
