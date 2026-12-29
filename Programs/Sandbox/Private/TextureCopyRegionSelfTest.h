#pragma once

#include <Core/Memory/Allocator.h>
#include <Graphics/Device.h>

namespace sandbox {

// 텍스처 사이 사각형 복사(CommandContext::CopyTextureRegion, Docs/Design/VirtualTexture 4.1절)를
// 실제 장치로 확인한다. 기대값은 같은 복사를 CPU에서 한 byte이고, 대상의 모든 mip·slice를 견주므로
// 사각형 밖이 그대로인지도 함께 본다.
// - 같은 형식(RGBA8): 배열의 mip·slice·위치, cube의 면, 한 기록 안에서 이어지는 복사(A → B → C)
// - sRGB 짝, 압축 형식끼리(mip 끝에 닿는 모자란 블록 포함)
// - 정수 texel → 압축 블록: 장치가 샘플하는 모든 압축 형식 × RG32Uint·RGBA16Uint·RGBA32Uint
// - 거절: 같은 텍스처, view, 패스의 attachment(다른 mip이어도), 되돌린 handle, 범위 밖, 다른 형식,
//   깊이. 거절한 복사는 대상을 바꾸지 않는다
// 압축 텍스처를 ReadTexture로 읽지 못하는 장치(OpenGL ES)는 기대 byte로 만든 텍스처와 나란히 그려
// 픽셀로 견준다. device는 호출 스레드가 소유한다. 실패 수를 돌려준다.
rocks::uint32 RunTextureCopyRegionChecks(const char* name, rocks::graphics::Device& device,
                                         rocks::Allocator& allocator) noexcept;

} // namespace sandbox
