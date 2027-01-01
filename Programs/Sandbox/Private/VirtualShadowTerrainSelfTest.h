#pragma once

#include <Core/Memory/Allocator.h>
#include <Graphics/Device.h>

namespace sandbox {

// 지형을 가상 그림자의 풀에 그리는 GPU self-test(Docs/Design/VirtualShadows 5.5절, Sandbox
// --renderer-self-test)다. heightmap으로 만든 기운 평면 네 조각을 점광원, spot, 방향광의 페이지에
// 그리고, 풀의 깊이가 평면의 식에서 150 cm 물러난 값과 같은지 본다. 조각마다 그리기, 레코드, GPU
// Scene 행이 다르고 하나는 움직이는 물체로 친다. LOD 섞기와 머티리얼은 렌더러 장면 시험이 본다.
// 가상 그림자를 쓰지 않는 장치에서는 돌지 않는다. 실패 수를 돌려준다.
rocks::uint32 RunVirtualShadowTerrainChecks(const char* name, rocks::graphics::Device& device,
                                            rocks::Allocator& allocator) noexcept;

} // namespace sandbox
