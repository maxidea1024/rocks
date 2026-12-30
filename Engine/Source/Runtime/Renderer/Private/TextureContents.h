#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <RenderBase/RenderHandle.h>

namespace rocks::graphics {

class Device;

} // namespace rocks::graphics

// 셰이더가 읽을 텍스처들의 지문이다(Docs/Design/RayScene 10.7절). 표본을 여러 프레임 쌓는 쪽이 앞의
// 표본을 버릴 때를 아는 데 쓴다.
namespace rocks::render {

// 다른 텍스처로 바뀌거나, 늦게 들어온 텍스처가 생기거나, 텍스처 스트리밍이 mip을 올리고 내리면
// 바뀐다. 그러지 않으면 옛 텍스처나 흐린 mip으로 찍은 표본이 정지 화면에 남는다. 장면과 카메라가
// 멈춰 있으면 mip도 곧 멈추므로 끝없이 바뀌지 않는다. 장치가 mip 수를 알려 주지 않으면 들어왔는지만
// 센다. 같은 텍스처의 픽셀을 덮어쓴 것(Device::UpdateTexture)은 보지 않는다.
//
//   contents = HashCombine(contents, TextureContents(device, handles, material.textures.View()));
ROCKS_RENDERER_API uint64 TextureContents(const graphics::Device& device,
                                          const RenderHandleTable& handles,
                                          Span<const RenderHandle> textures) noexcept;

} // namespace rocks::render
