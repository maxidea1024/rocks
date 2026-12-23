#pragma once

#include <Graphics/Device.h>

namespace sandbox {

// 스왑체인 색 공간(Renderer 51.8.16절 PP5d2)을 실제 장치로 확인한다. 숨긴 창의 스왑체인을
// sRGB → HDR10 → scRGB → sRGB로 바꾸며, 색 공간마다 clear 한 프레임의 백버퍼를 캡처해 값이 형식
// 그대로인지(HDR10은 10 bit 부호, scRGB는 1보다 큰 값과 음수), 크기를 바꿔도 색 공간이 남는지, 창이
// 놓인 화면의 휘도와 원색이 쓸 수 있는 값인지 본다. 창이 색 공간을 받지 않으면 Unsupported이고
// sRGB로 계속 그려지는지 본다. device는 호출 스레드가 소유한다. 실패 수를 돌려준다.
rocks::uint32 RunSwapChainColorSpaceChecks(const char* name, rocks::graphics::Device& device,
                                           rocks::Allocator& allocator) noexcept;

} // namespace sandbox
