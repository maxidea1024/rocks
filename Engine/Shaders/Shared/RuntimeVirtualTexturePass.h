// 가상 텍스처의 페이지를 그리고 압축하는 셰이더의 퍼뮤테이션
// 값이다(Docs/Design/VirtualTexture 6.3절, 6.5절).
// HLSL(VirtualTexture/RuntimeVirtualTexturePass.rsf, RuntimeVirtualTextureCompress.rsf,
// RuntimeVirtualTexturePack.rsf)은 전처리 값으로, C++ 렌더러는
// 열거형(RendererShaders/VirtualTextureShaderTypes.h RuntimeVirtualTexturePassOutput, RenderData
// VirtualTextureContent — static_assert로 대조)으로 쓴다.
#pragma once

// 페이지를 그리는 PS가 내는 것이다(차원 RUNTIME_VIRTUAL_TEXTURE_OUTPUT). target의 채널은 6.3절의
// 표다.
#define RUNTIME_VIRTUAL_TEXTURE_OUTPUT_BASE_COLOR 0
#define RUNTIME_VIRTUAL_TEXTURE_OUTPUT_BASE_COLOR_NORMAL_ROUGHNESS 1
#define RUNTIME_VIRTUAL_TEXTURE_OUTPUT_BASE_COLOR_NORMAL_SPECULAR 2
#define RUNTIME_VIRTUAL_TEXTURE_OUTPUT_MASK4 3
#define RUNTIME_VIRTUAL_TEXTURE_OUTPUT_WORLD_HEIGHT 4
#define RUNTIME_VIRTUAL_TEXTURE_OUTPUT_DISPLACEMENT 5

// 가상 텍스처가 담는 내용의 종류다(차원 VIRTUAL_TEXTURE_CONTENT, RenderData VirtualTextureContent와
// 같은 번호).
#define VIRTUAL_TEXTURE_CONTENT_BASE_COLOR 0
#define VIRTUAL_TEXTURE_CONTENT_MASK4 1
#define VIRTUAL_TEXTURE_CONTENT_BASE_COLOR_NORMAL_ROUGHNESS 2
#define VIRTUAL_TEXTURE_CONTENT_BASE_COLOR_NORMAL_SPECULAR 3
#define VIRTUAL_TEXTURE_CONTENT_BASE_COLOR_NORMAL_SPECULAR_YCOCG 4
#define VIRTUAL_TEXTURE_CONTENT_BASE_COLOR_NORMAL_SPECULAR_MASK_YCOCG 5
#define VIRTUAL_TEXTURE_CONTENT_WORLD_HEIGHT 6
#define VIRTUAL_TEXTURE_CONTENT_DISPLACEMENT 7
