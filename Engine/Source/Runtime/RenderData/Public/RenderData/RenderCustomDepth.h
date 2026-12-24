#pragma once

#include <Base/Types.h>

// 인스턴스 하나의 custom depth 값이다(Docs/Design/Renderer 51.9.5절 PP6b — UE UPrimitiveComponent
// bRenderCustomDepth·CustomDepthStencilValue·CustomDepthStencilWriteMask). 켠 인스턴스는 장면과
// 따로 된 깊이·스텐실 대상에 한 번 더 그려지고, 머티리얼 SceneTexture CustomDepth·CustomStencil이
// 그 값을 읽는다(외곽선·가려진 물체 표시 등).
//
// 사용 예:
//   render::RenderInstanceDesc desc;
//   desc.customDepth.enabled = true;
//   desc.customDepth.stencilValue = 3;
namespace rocks::render {

// 스텐실 쓰기 방식이다(UE ERendererStencilMask와 같은 순서). Default는 깊이 시험을 통과한 픽셀에만,
// 나머지는 깊이와 상관없이 그 bit에 쓴다.
enum class RenderStencilMask : uint8 {
    Default,
    Mask255,
    Mask1,
    Mask2,
    Mask4,
    Mask8,
    Mask16,
    Mask32,
    Mask64,
    Mask128
};

inline constexpr uint32 RenderStencilMaskCount = 10;

struct RenderCustomDepthDesc {
    bool enabled = false;
    uint8 stencilValue = 0;
    RenderStencilMask stencilMask = RenderStencilMask::Default;

    bool operator==(const RenderCustomDepthDesc&) const noexcept = default;
};

} // namespace rocks::render
