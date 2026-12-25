#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Graphics/Device.h>

namespace sandbox {

// 전역 거리장 GPU self-test(Docs/Design/Renderer 37.5c절 4, Sandbox --renderer-self-test)다. 식으로
// 만든 거리장의 객체들을 clipmap에 합치고, 자원을 되읽어 같은 표를 읽는 CPU 계산과 대조한다
// (GlobalDistanceFieldComparer). 표본 CS는 CPU 짝(Renderer/GlobalDistanceFieldSampling.h)과
// 대조한다.
// - 처음 만들기, 카메라 이동(일부와 전체), 객체 추가·삭제·이동, 양면 메시, 나눠 갱신하기, 늦게 온
//   mip, 층 하나로 합치기를 차례로 한다.
// - 객체가 모두 멀어지면 page가 모두 빈 목록으로 돌아온다.
// - 거리장을 끄면 GPU 자원이 없어진다.
// 장치가 지원하지 않으면(OpenGL) 돌지 않는다. 실패 수를 돌려준다.
rocks::uint32 RunGlobalDistanceFieldChecks(const char* name, rocks::graphics::Device& device,
                                           rocks::Allocator& allocator) noexcept;

} // namespace sandbox
