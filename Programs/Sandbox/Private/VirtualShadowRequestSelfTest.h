#pragma once

#include <Core/Memory/Allocator.h>
#include <Graphics/Device.h>

namespace sandbox {

// 화면 화소의 가상 그림자 페이지 요청 GPU self-test(Docs/Design/VirtualShadows 7.2절 "요청",
// Sandbox
// --renderer-self-test)다. 카메라, 깊이, GBuffer, 광원을 임의로 만들고 요청 pass의 결과를 CPU의
// 식(VirtualShadowRequestExpectation)과 견준다.
// - 화소가 읽을 페이지와 가장자리의 이웃 페이지가 모두 요청되고, 다른 페이지는 요청되지 않는다.
// - 받는 곳 mask도 켜야 할 칸이 모두 켜지고, 넘치게 켜지 않는다.
// - 반경과 원뿔 밖, 빛을 등진 화소, 거친 페이지만 두는 광원, 그림자가 없는 광원, light grid의
// 목록에
//   없는 광원은 요청하지 않는다.
// - 요청한 페이지의 수만큼 페이지를 준다.
// 가상 그림자를 쓰지 않는 장치에서는 돌지 않는다. 실패 수를 돌려준다.
rocks::uint32 RunVirtualShadowRequestChecks(const char* name, rocks::graphics::Device& device,
                                            rocks::Allocator& allocator) noexcept;

} // namespace sandbox
