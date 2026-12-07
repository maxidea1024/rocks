#pragma once

#include <Core/Memory/Allocator.h>
#include <Graphics/Device.h>

namespace sandbox {

// 후처리 사슬 self-test(Docs/Design/Renderer 29.5절 RS6a·29.7절 RS6b, Sandbox
// --renderer-self-test)다. 합성 SceneColor 둘 — 띠 장면(64×48 half, view (1, 1)–61×45, 어두운·밝은
// 절반, view 밖·마지막 열·행은 아주 밝은 값)과 점광 장면(400×240, view (4, 2)–390×236, 사각형·점·
// 선 광원 — bloom fast 단) — 로 render::AddPostChainPasses를 프레임 일곱 번 돌리고 readback을 CPU
// 참조(Renderer/PostExposure.h·PostBloom.h)와 대조한다.
// - histogram bucket = CPU quad 규칙 histogram(홀수 끝 열·행·view 밖 제외).
// - 노출 (배율, 목표, 평균, 보정) = CPU 한 걸음: 이력 없음·cut은 바로 목표, 1 f-stop 변화는 지수
//   구간, 4 f-stop 변화는 선형 구간, 수동 노출은 물리 카메라 고정 배율.
// - bloom(1단 크기) = CPU 6단 축소·Gaussian blur(half 반올림 포함) — 텍셀마다 상대 1% + 최대값
//   0.1%, 합은 1%. 세기 0이면 bloom pass가 없고, threshold는 노출 뒤 휘도로 자른다.
// - 표시 색(sRGB 8 bit) = CPU tone map(노출·bloom·vignette·32³ half LUT 삼선형) ±2, view 밖은 clear
//   검정.
// 활성 엔진 셰이더 집합(shaders::ActiveSet)을 쓴다. 실패 수를 돌려준다.
rocks::uint32 RunPostChainChecks(const char* name, rocks::graphics::Device& device,
                                 rocks::Allocator& allocator) noexcept;

} // namespace sandbox
