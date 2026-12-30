#pragma once

#include <Core/Memory/Allocator.h>
#include <Graphics/Device.h>

namespace sandbox {

// 장면 거리장 GPU self-test(Docs/Design/Renderer 37.5b절 4, Sandbox --renderer-self-test)다. 식으로
// 만든 구·상자 거리장을 다리 층의 변환을 거쳐 렌더러에 올리고, 표본 CS의 값을 같은 표와 byte를 읽는
// CPU 짝(Renderer/MeshDistanceFieldSampling.h)과 대조한다.
// - 프레임마다 mip이 하나씩 올라오고, 둘째 프레임에 큰 메시가 와서 atlas가 늘어난다(내용을 옮긴다).
// - 장면 둘이 한 그래프에서 atlas와 에셋 표를 함께 쓴다.
// - 거리장을 끄면 GPU 자원이 없어진다.
// 장치가 지원하지 않으면(OpenGL) 돌지 않는다. 실패 수를 돌려준다.
rocks::uint32 RunDistanceFieldChecks(const char* name, rocks::graphics::Device& device,
                                     rocks::Allocator& allocator) noexcept;

} // namespace sandbox
