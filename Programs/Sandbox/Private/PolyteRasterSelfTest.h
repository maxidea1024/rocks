#pragma once

#include <Core/Memory/Allocator.h>
#include <Graphics/Device.h>

namespace sandbox {

// Polyte 래스터 GPU self-test(Docs/Design/Polyte 7.2절, Sandbox --renderer-self-test)다. 구 여럿을
// 고르고 그린 visibility buffer를 배정밀도 CPU 기준(Renderer/PolyteRasterReference.h)과 픽셀마다
// 대조한다. 거울로 뒤집은 것, 가까운 평면에 걸친 것, 양면과 숨긴 섹션, 머티리얼 래스터의
// 섹션(그리지 않는다)이 있다.
// - 원근과 직교 view를 섞음, 소프트웨어만, 하드웨어만의 세 방식으로 그려 모두 기준과 맞는다.
// - 이전 HZB가 모두 가린 프레임도 Main과 Post의 두 래스터를 합치면 기준과 맞는다.
// - 구의 실루엣 안에 빈 픽셀이 없다.
// - voxel로 줄인 잎 다발(10.6.3절)도 같은 방식들로 그려 기준과 맞는다. 칸의 가림, 휜 것, 가까운
// 평면에
//   걸친 것이 있다.
// Polyte를 쓰지 않는 장치와 PolyteBuild가 없는 빌드(Release)에서는 돌지 않는다. 실패 수를 돌려준다.
rocks::uint32 RunPolyteRasterChecks(const char* name, rocks::graphics::Device& device,
                                    rocks::Allocator& allocator) noexcept;

} // namespace sandbox
