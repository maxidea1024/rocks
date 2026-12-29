#pragma once

#include <Core/Memory/Allocator.h>
#include <Graphics/Device.h>

namespace sandbox {

// 텍스처 스트리밍의 mip 전송을 실제 장치와 실제 렌더 lane으로 확인한다(Docs/Design/TextureStreaming
// 5.9.1절). 2D, 2D 배열, 3D 텍스처의 mip을 MipTransferQueue로 올리고 내린 뒤, 단계마다 모든 mip을
// 읽어 소스와 비교하고 처음에 받은 handle 그대로 셰이더로 읽는다. 전송 앞에는 옛 텍스처를 그리는
// 제출을 기다리지 않고 둔다. 읽는 중의 취소가 내용을 그대로 두는지도 본다. lane의 Thread와 Inline
// 두 방식을 돌린다. device는 호출 스레드가 소유한다. 실패 수를 돌려준다(진단은 stdout).
rocks::uint32 RunTextureStreamingChecks(const char* name, rocks::graphics::Device& device,
                                        rocks::Allocator& allocator) noexcept;

} // namespace sandbox
