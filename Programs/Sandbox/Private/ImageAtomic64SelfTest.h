#pragma once

#include <Core/Memory/Allocator.h>
#include <Graphics/Device.h>

namespace sandbox {

// 64 bit storage image(R64Uint, Docs/Design/ShaderSystem 7.2절 개정 93, Polyte PYR1)를 장치마다
// 확인한다. 렌더 그래프가 ImageAtomic64.rsf를 차례로 돌린다: CS가 4×4 R64Uint를 지우고, PS가
// InterlockedMax로 픽셀 값을 자기 texel과 (0, 0)에 쓰고, CS가 읽기 텍스처로 읽어 R32Uint 두 slice로
// 나눈다.
// - 모든 texel이 자기 값이고 (0, 0)은 마지막 픽셀의 값이다(64 bit 비교).
// - atomic64가 참인 D3D12·Vulkan 장치는 R64Uint가 Sampled·StorageWrite·StorageAtomic이다.
// - 그 밖의 장치는 건너뛴다(셰이더가 그 형식에 없다).
// 실패 수를 돌려준다.
rocks::uint32 RunImageAtomic64Checks(const char* name, rocks::graphics::Device& device,
                                     rocks::Allocator& allocator) noexcept;

} // namespace sandbox
