#pragma once

#include <ShaderCore/ShaderType.h>

// 가상 텍스처 엔진 셰이더 타입 이름이다(Docs/Design/VirtualTexture 4.2절). 원문은
// /Engine/Private/VirtualTexture/, 파라미터 구조체는
// RendererShaders/VirtualTextureShaderParameters.h다.
//
// 사용 예:
//   auto entry = set.FindEntry(render::VirtualTexturePageTableVertexType.hash,
//                              shader::NoVertexInputType);
namespace rocks::render {

// 페이지 테이블의 mip 하나에 고치기를 그리는 VS와 PS다(인스턴스 하나가 고치기 하나).
ROCKS_SHADER_TYPE_NAME(VirtualTexturePageTableVertexType, "VirtualTexturePageTableVertex");
ROCKS_SHADER_TYPE_NAME(VirtualTexturePageTablePixelType, "VirtualTexturePageTablePixel");

} // namespace rocks::render
