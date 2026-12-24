#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Graphics/Device.h>

namespace sandbox {

// 창 층 합성 self-test(Docs/Design/Renderer 51.8.17절 PP5d3, Sandbox --renderer-self-test)다. 장면
// 층과 UI 층의 색 판을 HDR10·scRGB·SDR로 합쳐 CPU 참조와 비교한다. 섞기와 UI 곡선 둘씩, 색각 보정,
// 층 하나가 없는 경우를 본다. 스왑체인 대신 텍스처에 쓰므로 HDR 화면이 없어도 된다. 활성 엔진
// 셰이더 집합(shaders::ActiveSet)을 쓴다. 실패 수를 돌려준다.
rocks::uint32 RunHdrCompositeChecks(const char* name, rocks::graphics::Device& device,
                                    rocks::Allocator& allocator) noexcept;

} // namespace sandbox
