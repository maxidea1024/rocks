#pragma once

#include <Core/Containers/Span.h>

#include "MaterialScenePathTranslucency.h"

// 장면 PA의 표면 아래 산란(Docs/Design/RayScene 12.8절)이다. 넓은 판을 놓고, 판에 들어간 빛이 앞과
// 뒤로 나오는 비율을 CPU가 따로 걸어 구한 답과 견준다. 고른 하늘은 두 쪽을 모두 비추고, 판 뒤의
// 방향광은 뚫고 나온 빛만 보여 준다.
namespace sandbox {

bool PathSceneScatters(PathTracingSceneContent content) noexcept;

rocks::Span<const PathTranslucencyBox> PathScatterPlates(PathTracingSceneContent content) noexcept;

// 판의 아래에서 비춘다.
rocks::render::RenderLightDesc PathScatterLight() noexcept;

void CheckPathScattering(PathTracingSceneContent content, const PathTracingSceneReadback& run,
                         PathTracingSceneCheckFn check) noexcept;

} // namespace sandbox
