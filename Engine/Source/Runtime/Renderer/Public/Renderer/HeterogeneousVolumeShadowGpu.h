#pragma once

#include <Base/Types.h>
#include <Core/Result.h>
#include <GraphicsTypes/PixelFormat.h>
#include <GraphicsTypes/Sampler.h>
#include <RenderGraph/RenderGraph.h>

// 이종 볼륨 Beer 그림자 맵의 GPU 공용 도우미다(Docs/Design/Renderer 47.5e절 HV6a). 맵 배열은
// view마다 하나(폭 r × 최대 면 수, 높이 r, 층 = 맵 수)이고, Deferred 직접광 pass와 반투명 pass가 짝
// 샘플러로 읽는다.
namespace rocks::render {

// 맵 배열 형식이다(UE PF_FloatRGBA — precision 1이면 PF_A32B32G32R32F).
inline constexpr graphics::PixelFormat HeterogeneousVolumeShadowMapFormat =
    graphics::PixelFormat::RGBA16Float;
inline constexpr graphics::PixelFormat HeterogeneousVolumeShadowMapFormat32 =
    graphics::PixelFormat::RGBA32Float;

// 맵 배열의 clear 값(T₀, T₁, τ₀, τ₁)이다: 무효(T₁ ≤ T₀)이고 어느 거리에서 읽어도 투과율 1이다
// (T₀ = RGBA16Float 최대 유한값 65504 — 넘는 거리는 ΔX = 0 갈래로 τ₀ = 1). dispatch가 빠진 텍셀도
// 그림자를 만들지 않는다(47.5e절 결정).
inline constexpr float HeterogeneousVolumeShadowClearDistance = 65504.0f;

// 맵 배열의 짝 샘플러다(bilinear, 세 축 clamp — UE TStaticSamplerState<SF_Bilinear, AM_Clamp…>).
//
// 예: parameters->heterogeneousVolumeShadowMaps.sampler =
//         SamplerOverride::Of(HeterogeneousVolumeShadowMapSampler());
ROCKS_RENDERER_API graphics::SamplerDesc HeterogeneousVolumeShadowMapSampler() noexcept;

// 맵이 없는 view가 묶는 1×1×1 RGBA16Float 배열을 만든다(clear 값으로 올린다 — 셰이더가 읽어도
// 투과율 1). 그래프 수명이다. 실패: 그래프 텍스처 생성·업로드 오류.
ROCKS_RENDERER_API Result<GraphTexture>
CreateHeterogeneousVolumeShadowMapEmpty(RenderGraph& graph) noexcept;

// AVSM 맵이 없는 view가 묶는 원소 넷 R32Uint 버퍼의 읽기 view를 만든다(0으로 올린다 — 기록이 없어
// 읽히지 않고, 읽어도 노드 0개라 투과율 1, 47.5e절 HV6b). 그래프 수명이다. 실패: 그래프 버퍼·view
// 생성·업로드 오류.
ROCKS_RENDERER_API Result<GraphBufferView>
CreateHeterogeneousVolumeShadowAvsmEmpty(RenderGraph& graph) noexcept;

} // namespace rocks::render
