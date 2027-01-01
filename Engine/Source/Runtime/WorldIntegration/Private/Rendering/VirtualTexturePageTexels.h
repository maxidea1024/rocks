#pragma once

#include <Core/Math/Transform.h>
#include <RenderData/RenderVirtualTextureTileSettings.h>
#include <RenderData/RenderVirtualTextureVolumeDesc.h>

// 가상 텍스처의 페이지에 필요한 텍스처의 크기를 정하는 식이다(Docs/Design/TextureStreaming
// 5.10.6절).
namespace rocks {

// volume의 가장 자세한 level에서 texel 하나가 덮는 world 길이(cm)다. 두 축 가운데 짧은 쪽이다.
// 가상 텍스처를 만들지 않는 볼륨(꺼짐, 크기가 0 이하인 축, 틀린 값)은 0이다. polyteOnly 볼륨은
// 만드는 것으로 본다: Polyte를 쓰는지는 렌더러가 안다.
//
// 예: 200 m × 200 m 볼륨에 256 × 256 타일이고 타일이 256 texel이면 20000 ÷ 65536 = 약 0.31 cm다.
ROCKS_WORLDINTEGRATION_API double
VirtualTexturePageTexelLength(const render::RenderVirtualTextureVolumeDesc& volume,
                              const render::RenderVirtualTextureTileSettings& settings) noexcept;

// 볼륨의 면을 따라 잰 길이에 곱하면, up에 수직인 면을 따라 잰 길이의 하한이 되는 값(0–1)이다.
// 볼륨의 Z축과 up이 이루는 각의 cos다. up은 길이가 1이거나 0이다. 0이면 1을 준다.
ROCKS_WORLDINTEGRATION_API double VirtualTextureTiltScale(const Transform& volume,
                                                          const Vec3d& up) noexcept;

} // namespace rocks
