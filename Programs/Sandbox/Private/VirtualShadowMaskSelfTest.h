#pragma once

#include <Core/Memory/Allocator.h>
#include <Graphics/Device.h>

namespace sandbox {

// 가상 그림자의 화면 마스크 GPU self-test(Docs/Design/VirtualShadows 10.8절, Sandbox
// --renderer-self-test)다. 땅과 상자를 화면과 그림자 맵에서 본 자료를 만들어 pass에 주고, 결과를
// CPU의 식(VirtualShadowMaskExpectation, VirtualShadowLocalMaskExpectation)과 견준다.
// - 광선의 차례, 난수, 표본, 성긴 페이지, 화면의 깊이를 따라 건너뛰는 거리, 두께와 옅어짐이 같다.
// - 빛을 받지 않는 화소는 0이고, 그림자를 그리지 못한 광원은 1이다.
// - 층은 광원 번호가 아니라 준 차례다. 화면 사각형이 텍스처의 구석이 아니어도 같다.
// - 지역 광원은 light grid 칸의 차례로 자리를 센다. 넘친 칸, 열여섯을 넘는 화소, 자리를 쓰지 않는
//   광원, 맵의 면을 넘는 광선이 섞여 있다.
// 가상 그림자를 쓰지 않는 장치에서는 돌지 않는다. 실패 수를 돌려준다.
rocks::uint32 RunVirtualShadowMaskChecks(const char* name, rocks::graphics::Device& device,
                                         rocks::Allocator& allocator) noexcept;

} // namespace sandbox
