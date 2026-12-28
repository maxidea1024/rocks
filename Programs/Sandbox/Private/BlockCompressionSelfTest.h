#pragma once

#include <Core/Memory/Allocator.h>
#include <Graphics/Device.h>

namespace sandbox {

// GPU 블록 압축(Engine/Shaders/Private/Compute/BlockCompressionBc.rsh·BlockCompressionEtc.rsh,
// Docs/Design/VirtualTexture 4.1절)을 실제 장치로 확인한다. 종류 열(BC1·BC3·BC4·BC5·BC3 YCoCg·ETC2
// RGB·ETC2 RGBA·EAC R11·EAC RG11·ETC2 YCoCg)마다:
// - compute shader가 정수 텍스처에 적은 블록을 읽어 CPU 디코더로 풀고, 원본과의 평균 제곱 오차를
//   무늬(한 색, 두 색 사이, 기울기, 섞임)마다 상한과 견준다. 장치가 그 압축 형식을 못 읽어도 한다.
// - 장치가 형식을 읽으면 같은 기록에서 압축 텍스처로 복사하고, 그려서 나온 값이 CPU 디코더와
//   같은지 본다.
// device는 호출 스레드가 소유한다. 실패 수를 돌려준다.
rocks::uint32 RunBlockCompressionChecks(const char* name, rocks::graphics::Device& device,
                                        rocks::Allocator& allocator) noexcept;

} // namespace sandbox
