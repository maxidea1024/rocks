#pragma once

#include <Core/Memory/Allocator.h>
#include <Graphics/Device.h>

namespace sandbox {

// 여러 스레드가 함께 파이프라인을 만드는 것을 실제 장치로 확인한다(Docs/Design/PipelinePrewarm
// 5.1·5.2절):
// - 캐시: 네 스레드(장치의 소유 스레드 포함)가 같은 요청 열두 개를 저마다 다른 차례로 청한다.
//   요청마다 모두 같은 파이프라인을 받고, 장치는 요청마다 한 번만 만든다.
// - 장치: 네 스레드가 캐시 없이 같은 파이프라인을 만든다. 모두 성공하고 handle이 서로 다르다
//   (root signature나 layout을 동시에 처음 만드는 길).
// 다른 스레드에서 만들 수 없는 장치(DeviceInfo::concurrentResourceCreation 거짓)에서는 소유
// 스레드만 한다. device는 부르는 스레드가 소유하고 DeviceShaders가 열려 있어야 한다. 실패 수를
// 돌려준다.
rocks::uint32 RunPipelineCompileChecks(const char* name, rocks::graphics::Device& device,
                                       rocks::Allocator& allocator) noexcept;

} // namespace sandbox
