#pragma once

#include <Core/Containers/Span.h>
#include <RenderData/RenderHeterogeneousVolumeDesc.h>
#include <RenderData/RenderIds.h>
#include <RenderData/RenderLightDesc.h>
#include <Renderer/PathTracingSystemSettings.h>

#include "MaterialScenePathTranslucency.h"

// 장면 PA의 연기(Docs/Design/RayScene 13.8절)다. 바닥 위에 매질이 고른 이질 볼륨 하나를 띄우고
// 해로 비춘다. 매질이 고르면 두께가 상자를 지난 길이로 정해지므로 CPU가 답을 식으로 구한다. 이질
// 볼륨의 격자를 만드는 형식(D3D12 SM6)에서만 그린다.
namespace sandbox {

bool PathSceneHasSmoke(PathTracingSceneContent content) noexcept;

rocks::Span<const PathTranslucencyBox> PathSmokeBoxes() noexcept;
rocks::render::RenderLightDesc PathSmokeLight() noexcept;
// material은 M_VolumeConstant다.
rocks::render::RenderHeterogeneousVolumeDesc
PathSmokeVolume(rocks::render::RenderMaterialId material) noexcept;
void SetPathSmokeSettings(rocks::render::PathTracingSystemSettings& settings) noexcept;

void CheckPathSmoke(const PathTracingSceneReadback& run, PathTracingSceneCheckFn check) noexcept;

} // namespace sandbox
