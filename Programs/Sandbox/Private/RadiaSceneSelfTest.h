#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Graphics/Device.h>

namespace sandbox {

// Radia 장면 표 GPU self-test(Docs/Design/Renderer 37.5f절 5, Sandbox --renderer-self-test)다.
// 카드가 있는 물체들(회전·비균등 크기·뒤집힘·먼 원점)을 두 장면에 놓고, 표를 읽는
// CS(RadiaSceneSample)의 값을 CPU의 카드와 대조한다.
// - 물체를 움직이고 빼고 더하고, 카메라를 옮겨 카드의 해상도를 바꾼다.
// - 카드 배치 시각화가 카드의 앞면과 모서리를 제자리에 그리고, 끄면 화면이 그대로다.
// - 장치가 지원하지 않게 되면 GPU 자원이 없어진다.
// 장치가 전역 거리장을 지원하지 않으면(OpenGL, 일부 D3D11) 돌지 않는다. 실패 수를 돌려준다.
rocks::uint32 RunRadiaSceneChecks(const char* name, rocks::graphics::Device& device,
                                  rocks::Allocator& allocator) noexcept;

} // namespace sandbox
