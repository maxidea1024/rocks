#pragma once

#include <Core/Memory/Allocator.h>
#include <Graphics/Device.h>

namespace sandbox {

// Radia가 읽는 closure 표면의 GPU 시험이다(Docs/Design/LayeredSurface 14.8절 LS7). 손으로 묶은 화소
// 열여섯 개에서 closure 번호마다 표면을 만들어, 되읽은 법선과 거칠기, 셰이딩 모델, clear coat 값이
// 묶은 값인지 견준다. 그 번호의 closure가 없는 화소는 Unlit이고, 여러 겹이 아닌 화소는 번호 0에서
// GBuffer 그대로다. GBuffer D가 없는 view도 확인한다. 다층 저장을 쿠킹하지 않는 셰이더 집합이면
// 건너뛴다. 실패 수를 돌려준다(진단은 stdout).
rocks::uint32 RunLayeredRadiaSurfaceChecks(const char* name, rocks::graphics::Device& device,
                                           rocks::Allocator& allocator) noexcept;

} // namespace sandbox
