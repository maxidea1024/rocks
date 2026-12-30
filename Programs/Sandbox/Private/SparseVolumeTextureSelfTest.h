#pragma once

#include <Core/Memory/Allocator.h>
#include <Graphics/Device.h>

namespace sandbox {

// sparse volume texture GPU self-test(Docs/Design/Renderer 48.8절 10·48.10절 6, Sandbox
// --renderer-self-test)다. 무늬로 만든 SVT들을 AllMips·RootOnly로 추가하고 CPU 값과 대조한다.
// - page table: 있는 page는 자기 mip(RootOnly는 root mip)의 tile을, 없는 page는 0을 가리킨다.
// - tile 텍스처: 상주 tile의 덧댄 18³ voxel이 원본과 같다(byte 일치).
// - 표본: voxel 중심·정수 mip(주소 방식 셋, 범위 밖 좌표 포함)은 그 voxel, 소수 mip은 두 mip의
//   보간, root만 상주면 root tile의 보간, binding이 없으면 0이다.
// 활성 엔진 셰이더 집합(shaders::ActiveSet)을 쓴다. 실패 수를 돌려준다.
rocks::uint32 RunSparseVolumeTextureChecks(const char* name, rocks::graphics::Device& device,
                                           rocks::Allocator& allocator) noexcept;

} // namespace sandbox
