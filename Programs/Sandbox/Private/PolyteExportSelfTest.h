#pragma once

#include <Core/Memory/Allocator.h>
#include <Graphics/Device.h>

namespace sandbox {

// Polyte의 깊이와 velocity 내보내기 GPU self-test(Docs/Design/Polyte 7.2절, Sandbox
// --renderer-self-test)다. 렌더러가 쓰는 Renderer/PolyteViewGpu.h를 그대로 돌리고, 장면 깊이보다
// 작은 view 사각형에 그린다.
// - 장면 깊이는 visibility buffer의 깊이와 bit까지 같고 사각형 밖은 비어 있다.
// - 이미 있던 더 가까운 깊이는 남고 그 자리에는 velocity도 쓰지 않는다.
// - velocity는 깊이에서 되살린 자리를 이전 변환과 이전 카메라로 옮긴 배정밀도 값과 맞는다.
// - voxel로 줄인 잎 다발도 같다. 휘는 다발의 velocity는 이전 곡선으로 옮긴 자리다.
// - velocity를 쓰지 않는 인스턴스의 픽셀에는 표지가 남는다.
// Polyte를 쓰지 않는 장치와 PolyteBuild가 없는 빌드(Release)에서는 돌지 않는다. 실패 수를 돌려준다.
rocks::uint32 RunPolyteExportChecks(const char* name, rocks::graphics::Device& device,
                                    rocks::Allocator& allocator) noexcept;

} // namespace sandbox
