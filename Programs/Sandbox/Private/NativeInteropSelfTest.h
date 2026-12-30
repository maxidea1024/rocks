#pragma once

#include <Core/Memory/Allocator.h>
#include <Graphics/Device.h>

namespace sandbox {

// native 접근(Docs/Design/Renderer 50.7절 UP3a1)을 실제 장치로 확인한다: nativeInterop 능력과
// GetNativeDevice의 일치(API·장치·queue·Vulkan instance·함수 포인터), GetNativeTexture의
// 자원·형식·크기, attachment 없는 pass의 Begin/EndNativeCommands 짝(두 번 Begin·render pass 안은
// WrongContext), End 뒤 Rocks 복사 결과(상태 캐시 무효 뒤 기록이 이어지고 D3D11은 앞 기록을 먼저
// 실행), 검증 계층 오류 0. nativeInterop이 없는 장치는 모든 호출이 Unsupported인지 본다. device는
// 호출 스레드가 소유한다. 실패 수를 돌려준다.
rocks::uint32 RunNativeInteropChecks(const char* name, rocks::graphics::Device& device,
                                     rocks::Allocator& allocator) noexcept;

} // namespace sandbox
