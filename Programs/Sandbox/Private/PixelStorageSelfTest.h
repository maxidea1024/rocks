#pragma once

#include <Core/Memory/Allocator.h>
#include <Graphics/Device.h>

namespace sandbox {

// PS storage image 쓰기(Docs/Design/Renderer 52.11절 TLV5b1, ShaderSystem 7.2절 13항, RenderBase
// 개정 93)를 장치마다 확인한다. 렌더 그래프 Raster pass 하나가 4×4 R8Unorm 대상(쓰기 마스크 0)에
// PixelStorage.rsf MarkPS를 그려 4×4×2 R32Uint 3D 텍스처(UavGraphics 접근)의 slice 0에 x + 4y + 1,
// slice 1에 100 + x를 쓴다:
// - 쓰기 텍스처를 묶지 않은 그리기는 무시된다(IgnoredDraws 1).
// - 묶은 뒤 같은 패스의 두 그리기(같은 값)가 모든 texel을 기대값으로 남긴다.
// - 같은 것을 렌더 타깃 없이 4×4 범위로 한 번 더 그린다(RenderBase GX15, MarkOnlyPS). 지원하지 않는
//   장치(DeviceLimits::emptyPassExtent 0)에서는 파이프라인과 BeginPass가 Unsupported여야 한다.
// - pixelStores가 없는 장치는 파이프라인 생성이 Unsupported이고 나머지는 건너뛴다.
// 실패 수를 돌려준다.
rocks::uint32 RunPixelStorageChecks(const char* name, rocks::graphics::Device& device,
                                    rocks::Allocator& allocator) noexcept;

} // namespace sandbox
