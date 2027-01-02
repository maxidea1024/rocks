#pragma once

#include <Core/Memory/Allocator.h>
#include <Graphics/Device.h>

namespace sandbox {

// 텍스처와 버퍼를 큰 heap 안에 나누어 놓는 일(RenderBase 6.7절)을 실제 장치로 확인한다.
// - 크기가 다른 텍스처와 버퍼를 저마다 다른 값으로 채워 만들고, 하나 걸러 놓은 뒤 GPU를 기다려 그
//   자리에 다시 만든다. 모두 읽어 저마다의 값인지 본다(구간이 겹치면 값이 섞인다).
// - 버퍼를 view보다 먼저 놓으면 view를 놓을 때까지 구간이 돌아가지 않는다(D3D12).
// - CreateZeroedBuffer의 내용이 0이다(앞 자원이 쓰던 자리를 받지 않는다).
// - 검증 오류가 늘지 않는다.
// 모든 장치에서 돈다. device는 호출 스레드가 소유한다. 실패 수를 돌려준다.
rocks::uint32 RunResourceHeapChecks(const char* name, rocks::graphics::Device& device,
                                    rocks::Allocator& allocator) noexcept;

} // namespace sandbox
