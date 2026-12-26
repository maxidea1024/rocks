#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Graphics/Device.h>

namespace sandbox {

// Device::ClearRenderTexture를 실제 장치로 확인한다(Docs/Design/RenderTargetTexture.ko.md 5.1절):
// render target 에셋의 형식 열셋과 차원 넷에서 모든 mip과 층의 값, 다시 지우기, 거부하는 대상.
// 장치가 만들 수 없는 조합은 건너뛴다. device는 호출 스레드가 소유한다. 실패 수를 돌려준다.
rocks::uint32 RunRenderTextureClearChecks(const char* name, rocks::graphics::Device& device,
                                          rocks::Allocator& allocator) noexcept;

} // namespace sandbox
