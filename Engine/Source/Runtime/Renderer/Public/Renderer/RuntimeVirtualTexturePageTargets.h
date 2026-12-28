#pragma once

#include <Base/Types.h>
#include <Graphics/DeviceTypes.h>
#include <Graphics/PipelineState.h>
#include <GraphicsTypes/PixelFormat.h>
#include <RenderData/VirtualTextureEnums.h>
#include <Renderer/RuntimeVirtualTextureLayout.h>
#include <RendererShaders/VirtualTextureShaderTypes.h>

namespace rocks::material {
struct MaterialShaderTraitsFixed;
}

namespace rocks::render {

// 페이지를 그리는 pass가 한 번에 쓰는 색 target의 최대 수다.
inline constexpr uint32 RuntimeVirtualTextureMaxTargets = 3;

// 런타임 가상 텍스처의 페이지를 그리는 색 target들이다(Docs/Design/VirtualTexture 6.3절). 타일은
// 여기에 그린 뒤 압축하거나 모아서 풀로 복사한다.
struct RuntimeVirtualTexturePageTargets {
    RuntimeVirtualTexturePassOutput output = RuntimeVirtualTexturePassOutput::BaseColor;
    uint32 count = 0;
    graphics::PixelFormat formats[RuntimeVirtualTextureMaxTargets] = {};
    // 아무것도 그리지 않은 자리의 값이다. 법선은 (0, 0, 1)이고 나머지는 0이다.
    graphics::ClearColor clears[RuntimeVirtualTextureMaxTargets] = {};
};

// layout은 이 장치에서 고른 것(ChooseRuntimeVirtualTextureLayout)이다.
//
// 사용 예:
//   const auto targets =
//       ChooseRuntimeVirtualTexturePageTargets(device, shape.values.content, shape.layout);
//   for (uint32 index = 0; index < targets.count; ++index) {
//       desc.format = targets.formats[index];
//   }
ROCKS_RENDERER_API RuntimeVirtualTexturePageTargets ChooseRuntimeVirtualTexturePageTargets(
    const graphics::Device& device, VirtualTextureContent content,
    const RuntimeVirtualTextureLayout& layout) noexcept;

// 머티리얼이 내는 출력의 bit(VirtualTextureOutputBit)다. 엔진 기본 머티리얼은 표면의 값으로 모두
// 낸다.
ROCKS_RENDERER_API uint8
RuntimeVirtualTextureMaterialOutputs(const material::MaterialShaderTraitsFixed& traits) noexcept;

// target 하나의 블렌드다. 앞에 그린 것 위에 불투명도로 섞고, 높이는 큰 값을 남긴다. 머티리얼이 내지
// 않는 출력(outputs에 없는 bit)의 채널은 닫아 밑의 값을 남긴다.
ROCKS_RENDERER_API graphics::ColorTargetBlend
RuntimeVirtualTexturePageBlend(RuntimeVirtualTexturePassOutput output, uint32 target,
                               uint8 outputs) noexcept;

} // namespace rocks::render
