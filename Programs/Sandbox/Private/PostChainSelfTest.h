#pragma once

#include <Core/Memory/Allocator.h>
#include <Graphics/Device.h>

namespace sandbox {

// 후처리 사슬 self-test(Docs/Design/Renderer 29.5절 RS6a, Sandbox --renderer-self-test)다. 합성
// SceneColor(64×48 half, view 사각형 (1, 1)–61×45, 어두운·밝은 절반, view 밖·마지막 열·행은 아주
// 밝은 값)로 render::AddPostChainPasses를 프레임 다섯 번 돌리고 readback을 CPU 참조
// (Renderer/PostExposure.h)와 대조한다.
// - histogram bucket = CPU quad 규칙 histogram(홀수 끝 열·행·view 밖 제외).
// - 노출 (배율, 목표, 평균, 보정) = CPU 한 걸음: 이력 없음·cut은 바로 목표, 1 f-stop 변화는 지수
//   구간, 4 f-stop 변화는 선형 구간, 수동 노출은 물리 카메라 고정 배율.
// - 표시 색(sRGB 8 bit) = CPU tone map(노출·vignette·32³ half LUT 삼선형) ±2, view 밖은 clear 검정.
// 활성 엔진 셰이더 집합(shaders::ActiveSet)을 쓴다. 실패 수를 돌려준다.
rocks::uint32 RunPostChainChecks(const char* name, rocks::graphics::Device& device,
                                 rocks::Allocator& allocator) noexcept;

} // namespace sandbox
