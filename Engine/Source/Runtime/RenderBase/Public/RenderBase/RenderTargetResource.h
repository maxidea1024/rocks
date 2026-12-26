#pragma once

#include <Graphics/DeviceTypes.h>
#include <GraphicsTypes/Sampler.h>
#include <RenderBase/RenderHandle.h>
#include <RenderBase/RenderLane.h>

// 셰이더가 읽는 render target을 렌더 lane에서 만들고 고치는 작업이다(Docs/Design/
// RenderTargetTexture.ko.md 5.1절). 에셋의 render target(TextureRenderCache)과 실행 중에 만든
// render target이 함께 쓴다. 쿠킹 텍스처의 CreateCookedTextureOnLane에 해당한다.
//
// 사용 예(게임 lane):
//   auto handle = lane.ReserveHandle(RenderResourceKind::Texture);
//   RenderTargetCreation creation;
//   creation.handle = handle.Value();
//   creation.desc = desc;                         // usage는 RenderTarget(필요하면 | Storage)
//   creation.clearColor = graphics::ClearColor{0.0f, 0.0f, 0.0f, 1.0f};
//   lane.PostResource(Move(creation), &CreateRenderTargetOnLane);
//   // 통지 ResourceReady·ResourceFailed를 받는다. 다 쓰면 lane.Retire(handle).
namespace rocks::render {

// 만들 render target이다.
struct RenderTargetCreation {
    RenderHandle handle;
    graphics::TextureDesc desc;
    // 처음 내용이다(모든 mip과 층).
    graphics::ClearColor clearColor;
};

// 렌더 lane 작업이다: 장치 텍스처를 만들고 clearColor로 지운 뒤 creation.handle에 잇고
// ResourceReady를 통지한다. 만들거나 지우지 못하면 handle을 Failed로 두고 ResourceFailed(오류)를
// 통지한다(로그는 통지를 받는 쪽이 남긴다). handle이 이미 Retire됐으면 만든 텍스처를 장치에
// Retire하고 통지하지 않는다.
ROCKS_RENDERBASE_API void CreateRenderTargetOnLane(RenderLaneContext& context,
                                                   RenderTargetCreation& creation) noexcept;

// 기본 샘플러만 바꿀 텍스처다.
struct TextureSamplerChange {
    RenderHandle handle;
    graphics::SamplerDesc sampler;
};

// 렌더 lane 작업이다: change.handle의 기본 샘플러를 바꾼다(Device::SetTextureSampler — handle과
// 내용은 그대로다). 장치 텍스처가 없으면(만들지 못했거나 이미 Retire) 아무것도 하지 않는다. 장치가
// 거절하면 Error를 남기고 옛 샘플러가 남는다.
ROCKS_RENDERBASE_API void SetTextureSamplerOnLane(RenderLaneContext& context,
                                                  TextureSamplerChange& change) noexcept;

// 내용을 지울 render target이다.
struct RenderTargetClear {
    RenderHandle handle;
    graphics::ClearColor color;
};

// 렌더 lane 작업이다: clear.handle의 모든 mip과 층을 color로 지운다(Device::ClearRenderTexture).
// 장치 텍스처가 없으면(만들지 못했거나 이미 Retire) 아무것도 하지 않는다. 장치가 거절하면 Error를
// 남기고 내용은 그대로다.
ROCKS_RENDERBASE_API void ClearRenderTargetOnLane(RenderLaneContext& context,
                                                  RenderTargetClear& clear) noexcept;

} // namespace rocks::render

ROCKS_LANE_TRANSFERABLE(rocks::render::RenderTargetCreation);
ROCKS_LANE_TRANSFERABLE(rocks::render::TextureSamplerChange);
ROCKS_LANE_TRANSFERABLE(rocks::render::RenderTargetClear);
