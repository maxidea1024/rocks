#pragma once

#include <Core/Memory/Allocator.h>
#include <Graphics/Device.h>

namespace sandbox {

// 가상 그림자의 페이지 관리 GPU self-test(Docs/Design/VirtualShadows 7.2절 "할당", Sandbox
// --renderer-self-test)다. 카메라와 광원을 임의로 바꾸며 화면 하나나 둘의 요청을 넣고, GPU의 결과를
// CPU 기준(Renderer/VirtualShadowPageReference.h)과 칸마다 견준다.
// - 페이지 표, 플래그와 받는 곳 mask, 페이지 기록, 페이지의 차례, 초기화 목록이 모두 같다. 풀이
// 넘친
//   프레임도 같다.
// - 초기화한 페이지만 풀의 내용이 바뀐다: 비운 것은 두 층이 0, 복사한 것은 두 층이 같다.
// - 풀의 크기가 바뀌거나 맵 목록을 건너뛰면 처음부터 다시 맞는다.
// - 몇 프레임 뒤에 온 통계가 기준의 수와 같다.
// 가상 그림자를 쓰지 않는 장치에서는 돌지 않는다. 실패 수를 돌려준다.
rocks::uint32 RunVirtualShadowPagesChecks(const char* name, rocks::graphics::Device& device,
                                          rocks::Allocator& allocator) noexcept;

} // namespace sandbox
