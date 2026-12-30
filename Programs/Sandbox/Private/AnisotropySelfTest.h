#pragma once

#include <Core/Memory/Allocator.h>
#include <Graphics/Device.h>

namespace sandbox {

// 장치 기본 이방성(Device::SetDefaultMaxAnisotropy, Docs/Design/Renderer 33.4절)을 실제 장치로
// 확인한다. 고주파 체커(mip 0)와 mip마다 다른 단색의 256 텍스처를 샘플러 0(AnisotropicLinear)으로
// 만들어 이방성 비 16의 스치는 바닥(Texture.rsf GrazingPS)에 그린다.
// - (a) 기본값 1과 16의 결과가 64 pixel 이상 다르다(생성 때 값에 묶이지 않고 다시 풀린다).
// - (b) 기본 16 = 명시 16 SetSampler, 기본 1 = 명시 1 SetSampler(byte까지 같다).
// - (c) 1 → 16 → 1에서 마지막이 처음과 byte까지 같다.
// - (d) 같은 텍스처의 전체 mip view도 같이 바뀐다.
// - (e) maxAnisotropy 0 desc를 SetSampler로 준 결과가 기본 16에서 명시 16과 같다.
// - (f) 기록이 열린 동안 SetDefaultMaxAnisotropy는 Busy이고 값은 그대로다.
// 장치 한도(limits.samplerAnisotropy)가 1 이하면 건너뜀을 출력하고 기본값이 1로 잘리는지만
// 단언한다. 끝나면 시작 때 기본값으로 되돌린다. device는 호출 스레드가 소유한다. 실패 수를
// 돌려준다.
rocks::uint32 RunAnisotropyChecks(const char* name, rocks::graphics::Device& device,
                                  rocks::Allocator& allocator) noexcept;

} // namespace sandbox
