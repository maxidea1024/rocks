#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <RenderData/RenderIds.h>

namespace rocks::render {

// 인스턴스 하나가 그려 넣을 수 있는 가상 텍스처의 수다.
inline constexpr usize RenderMaxVirtualTexturesPerInstance = 8;

// 런타임 가상 텍스처에 그리는 물체를 주 pass에도 그리는지다(UE ERuntimeVirtualTextureMainPassType과
// 같은 순서 — Docs/Design/VirtualTexture 8.2절).
enum class RenderVirtualTextureMainPass : uint8 {
    // 주 pass에 그리지 않는다.
    Never,
    // 그려 넣을 가상 텍스처의 볼륨이 hidePrimitives를 켰을 때만 뺀다.
    FromVirtualTexture,
    Always
};

// 인스턴스가 런타임 가상 텍스처에 그려지는 방식이다(Docs/Design/VirtualTexture 8.1절). textures가
// 비면 나머지는 읽지 않는다.
//
// 사용 예:
//   const render::RenderVirtualTextureId ground{groundTextureAsset};
//   desc.virtualTexture.textures = Span<const render::RenderVirtualTextureId>(&ground, 1);
struct RenderPrimitiveVirtualTextureDesc {
    // 그려 넣을 가상 텍스처다. null은 넣지 않는다. 장면이 복사한다(packet arena 수명).
    Span<const RenderVirtualTextureId> textures;
    // 그릴 때의 메시 LOD에 더한다.
    int8 lodBias = 0;
    // 가장 거친 level부터 이 수만큼에는 그리지 않는다.
    uint8 cullMips = 0;
    // 페이지에서 2의 이 값 제곱 texel보다 작게 나오면 그리지 않는다.
    uint8 minCoverage = 0;
    RenderVirtualTextureMainPass mainPass = RenderVirtualTextureMainPass::FromVirtualTexture;
    // 0보다 크면, 목록의 가상 텍스처가 장면에 있을 때 최대 그리기 거리(cm)를 이 값까지 줄인다(UE
    // VirtualTextureMainPassMaxDrawDistance). 멀리서는 가상 텍스처의 그림만 남는다.
    double mainPassMaxDrawDistance = 0.0;
    // 주 pass에서 빠져도 그림자를 드리우는가다(UE bCastHiddenShadow).
    bool castHiddenShadow = false;
};

} // namespace rocks::render
