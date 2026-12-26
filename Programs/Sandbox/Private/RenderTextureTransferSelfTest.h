#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Graphics/Device.h>

namespace sandbox {

// render target 텍스처의 CPU 올리기(Device::UpdateTexture·UpdateTextureRegion)와 비동기 읽기
// (Device::RequestReadback)를 실제 장치로 확인한다(Docs/Design/RenderTargetTexture.ko.md 5.3절,
// 5.5절): render target 에셋의 형식 열셋과 차원 넷에서 (mip, 층)마다 다른 값을 올리고 그 이미지만
// 읽어 견준다. 패스 앞뒤의 순서와 거부하는 대상도 본다. 장치가 만들 수 없는 조합은 건너뛴다.
// device는 호출 스레드가 소유한다. 실패 수를 돌려준다.
rocks::uint32 RunRenderTextureTransferChecks(const char* name, rocks::graphics::Device& device,
                                             rocks::Allocator& allocator) noexcept;

} // namespace sandbox
