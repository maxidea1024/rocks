#pragma once

#include <Core/Containers/Span.h>
#include <RenderData/RenderLightDesc.h>
#include <RenderData/ViewDesc.h>

#include "MaterialScenePathTranslucency.h"

// 장면 PA의 안개와 대기, 구름(Docs/Design/RayScene 13.6절)이다. 한 번만 튕기게 두면 보이는 빛은
// 자체발광과 한 번 산란한 햇빛뿐이라, CPU가 광선을 잘게 나누어 더한 값이 답이다.
namespace sandbox {

bool PathSceneHasFog(PathTracingSceneContent content) noexcept;
// 구름은 대기 안에 있다.
bool PathSceneHasAtmosphere(PathTracingSceneContent content) noexcept;
bool PathSceneHasClouds(PathTracingSceneContent content) noexcept;

// 안개나 대기가 없는 내용이면 present가 거짓이다.
rocks::render::RenderHeightFogDesc PathSceneFog(PathTracingSceneContent content) noexcept;
rocks::render::RenderSkyAtmosphereDesc
PathSceneAtmosphere(PathTracingSceneContent content) noexcept;
// material은 M_VolumeConstant다.
rocks::render::RenderVolumetricCloudDesc
PathSceneClouds(PathTracingSceneContent content, rocks::render::RenderMaterialId material) noexcept;

rocks::Span<const PathTranslucencyBox> PathVolumeBoxes(PathTracingSceneContent content) noexcept;
// 안개의 해, 또는 대기 광원 둘이다.
rocks::render::RenderLightDesc PathVolumeLight(PathTracingSceneContent content,
                                               rocks::uint32 light) noexcept;
// 대기는 카메라가 하늘을 올려다본다.
void SetPathVolumeView(PathTracingSceneContent content, rocks::render::ViewDesc& view) noexcept;
void SetPathVolumeSettings(PathTracingSceneContent content,
                           rocks::render::PathTracingSystemSettings& settings) noexcept;

void CheckPathVolume(PathTracingSceneContent content, const PathTracingSceneReadback& run,
                     PathTracingSceneCheckFn check) noexcept;

} // namespace sandbox
