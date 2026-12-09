#pragma once

#include <Core/Memory/Allocator.h>
#include <Graphics/Device.h>

namespace sandbox {

// RS8a MSAA resolve·표본 펼치기(Docs/Design/Renderer 31.7절)를 실제 장치로 확인한다. 표본 수
// 2·4마다 패턴 PS(MsaaPattern.rsf — SV_SampleIndex로 표본마다 알려진 색·velocity·깊이, 가장자리처럼
// 섞인 픽셀과 같은 깊이 표본 포함)로 MSAA 색(RGBA16Float)·velocity(RG16Float)·깊이(장면 깊이
// 형식)를 채우고 렌더러 그래프 도우미(AddMsaaResolvePasses·AddMsaaUnpackPass)를 돌린다:
// - 펼친 표본이 패턴 값 그대로다(색·velocity bit, 깊이 D32 bit·D24 양자화 1단계 안).
// - resolve 셋이 펼친 표본의 CPU 참조(Renderer/MsaaResolve.h)와 같다: 깊이·velocity bit(깊이와 같은
//   표본), 색 half 상대 1e-3. 사각형 밖은 clear 값이다.
// - 장치 표본 수 판정(SelectMsaaSampleCount)이 4를 받는 장치에서 4다.
// 활성 엔진 셰이더 집합(shaders::ActiveSet)과 Sandbox 셰이더를 쓴다. 실패 수를 돌려준다.
rocks::uint32 RunMsaaResolveChecks(const char* name, rocks::graphics::Device& device,
                                   rocks::Allocator& allocator) noexcept;

} // namespace sandbox
