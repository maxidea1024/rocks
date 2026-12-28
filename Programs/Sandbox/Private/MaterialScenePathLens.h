#pragma once

#include <RenderData/ViewDesc.h>

#include "MaterialScenePathTracing.h"

// 장면 PA의 렌즈(Docs/Design/RayScene 11.3절)다. 스스로 빛나는 상자 셋을 초점면과 그 앞뒤에 둔다.
// CPU가 같은 얇은 렌즈의 점들에서 광선을 쏘아 구한 그림과 견준다. 렌즈는 세로가 가로의 두 배다.
namespace sandbox {

// 초점 거리와 조리개를 정하고 참조 피사계 심도를 켠다.
void SetPathLens(rocks::render::ViewDesc& view) noexcept;

void CheckPathLens(const PathTracingSceneReadback& run, PathTracingSceneCheckFn check) noexcept;

} // namespace sandbox
