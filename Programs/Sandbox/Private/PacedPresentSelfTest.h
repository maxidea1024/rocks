#pragma once

#include <Core/Memory/UniquePtr.h>
#include <Graphics/Device.h>

namespace sandbox {

// 프레임 생성의 표시(Renderer 57.6절 FG3)를 실제 장치로 확인한다. 숨긴 창의 스왑체인을 Paced로 바꿔
// 두 장씩 내보내며 본다: 잘못된 차례의 오류 코드, 내보낸 수, 백버퍼에 담긴 그림과 그 차례, 표시
// 텍스처의 내용이 표시 뒤에도 남는지, 크기·색 공간·방식 바꾸기, 최소화, 프레임이 남은 채 스왑체인
// 놓기, 검증 오류 0. 표시 간격은 출력만 하고 통과 조건으로 쓰지 않는다. pacedPresent가 없는 장치는
// Unsupported인지만 본다. device는 호출 스레드가 소유한다. 실패 수를 돌려준다.
rocks::uint32 RunPacedPresentChecks(const char* name, rocks::graphics::Device& device,
                                    rocks::Allocator& allocator) noexcept;

// Paced 스왑체인과 아직 나가지 않은 프레임이 있는 채로 장치를 닫는다. 멈추거나 죽지 않아야 한다.
// 실패 수를 돌려준다.
rocks::uint32 RunPacedPresentShutdownChecks(const char* name,
                                            rocks::UniquePtr<rocks::graphics::Device> device,
                                            rocks::Allocator& allocator) noexcept;

} // namespace sandbox
