#pragma once

#include <Core/Memory/Allocator.h>
#include <Graphics/Device.h>

namespace sandbox {

// 표면 저장 시각화의 GPU 시험이다(Docs/Design/LayeredSurface 13.6절 LS6). 손으로 묶은 화소 열여섯
// 개 (배치 전부와 빈 화소)를 다층 저장과 GBuffer 저장으로 그려 확인한다:
// - 색으로 보이는 네 종류가 CPU에서 구한 색과 음영이고, 색 표본도 같은 색이다. 빈 화소는 어두운
// 원래
//   화면이고 Closures의 첫 칸은 원래 화면이다.
// - 속성표의 글자를 글꼴로 되읽은 값이 묶은 값이다. 표 밖은 원래 화면이고 고른 화소에 테두리가
// 있다. 실패 수를 돌려준다(진단은 stdout).
rocks::uint32 RunLayeredVisualizeChecks(const char* name, rocks::graphics::Device& device,
                                        rocks::Allocator& allocator) noexcept;

} // namespace sandbox
