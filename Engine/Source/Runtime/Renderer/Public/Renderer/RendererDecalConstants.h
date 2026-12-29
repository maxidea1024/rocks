#pragma once

#include <Renderer/DecalRendering.h>
#include <Renderer/RenderView.h>
#include <RendererShaders/RendererShaderParameters.h>

namespace rocks::render {

// decal 하나의 Decal 상수다(HLSL Decal/DecalSupply.rsh). 원점은 상위와 하위로 나눈다(UE
// DecalPositionHigh·MakeToRelativeWorldMatrix). 화면에 그리는 pass와 광선이 맞은 자리에 쌓는
// pass(Docs/Design/RayScene 10.15.3절)가 함께 쓴다.
//
// 사용 예:
//   DecalConstants constants = MakeDecalConstants(decal, view);
ROCKS_RENDERER_API DecalConstants MakeDecalConstants(const ViewDecal& decal,
                                                     const RenderView& view) noexcept;

} // namespace rocks::render
