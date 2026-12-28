// View 상수 viewFlags의 view 종류 bit다(Docs/Design/Renderer 51.5.9절 PP2d). HLSL은 전처리 정의로,
// C++ 렌더러(RendererShaders/RendererShaderParameters.h)는 같은 값의 상수와 대조(static_assert —
// Renderer.cpp)로 쓴다. bit 1·2는 Shared/SubsurfaceProfileLayout.h, 4–64는
// Shared/AlphaHoldoutDefinitions.h다.
#pragma once

// 이 view가 Deferred다(C++ ViewFlagDeferred — UE FORWARD_SHADING 0).
#define VIEW_FLAG_DEFERRED 128
// 이 view가 거울 view다(C++ ViewFlagMirrored — UE View.CullingSign −1).
#define VIEW_FLAG_MIRRORED 256
// Radia가 이 view의 간접 확산광을 만든다(C++ ViewFlagRadiaGather — 37.5m절 6). 불투명 표면은 sky
// light의 확산을 더하지 않는다.
#define VIEW_FLAG_RADIA_GATHER 512
// 이 view가 겉층의 거친 굴절을 저장하고 흐린다(C++ ViewFlagLayeredRoughRefraction —
// LayeredSurface 11.2절).
#define VIEW_FLAG_LAYERED_ROUGH_REFRACTION 1024
// 이 view의 직접광이 거친 확산(DiffuseRough)을 쓴다(C++ ViewFlagRoughDiffuse —
// LayeredSurface 12.1절).
#define VIEW_FLAG_ROUGH_DIFFUSE 2048
// 장면에 구운 조명을 쓰는 물체가 있다(C++ ViewFlagBakedLighting — 30.6.8절 RS7e3). GBuffer C 알파가
// AO 대신 간접 조도를 담고, 반사 capture를 그 조도와 섞는다.
#define VIEW_FLAG_BAKED_LIGHTING 4096
// 이 view는 가상 텍스처의 두 level을 섞는 대신 level에 noise를 더해 하나만 읽는다(C++
// ViewFlagVirtualTextureNoise — Docs/Design/VirtualTexture 7.8절). 시간 누적 anti-aliasing이
// noise를 없애는 view만이다.
#define VIEW_FLAG_VIRTUAL_TEXTURE_NOISE 8192
