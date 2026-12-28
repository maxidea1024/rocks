#pragma once

#include <Core/Memory/Allocator.h>
#include <Graphics/Device.h>

namespace sandbox {

// 가상 텍스처의 GPU 쪽(render::VirtualTextureGpu, Docs/Design/VirtualTexture 4장)을 실제 장치로
// 확인한다. 페이지마다 색이 다른 무늬를 채우는 생산자를 쓰고, 화면의 모든 픽셀을 CPU에서 계산한
// 값과 견준다.
// - 처음에는 잠근 가장 거친 페이지가 보이고, 피드백이 돌면 원한 level이 보인다
// - 페이지 경계와 가상 텍스처의 끝에서 이웃 타일의 색이 새지 않는다(테두리)
// - 올라온 페이지의 집합이 CPU가 계산한 집합과 같다(그 조상만 더 있을 수 있다)
// - 다시 그리게 한 페이지만 바뀌고, 풀의 크기를 바꾸면 처음부터 다시 채운다
// PS가 저장 이미지에 쓰지 못하는 장치는 피드백 대신 미리 부르기로 같은 화면을 확인한다. device는
// 호출 스레드가 소유한다. 실패 수를 돌려준다.
rocks::uint32 RunVirtualTextureChecks(const char* name, rocks::graphics::Device& device,
                                      rocks::Allocator& allocator) noexcept;

} // namespace sandbox
