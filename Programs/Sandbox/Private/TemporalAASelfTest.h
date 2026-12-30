#pragma once

#include <Core/Memory/Allocator.h>
#include <Graphics/Device.h>

namespace sandbox {

// TAA self-test(Docs/Design/Renderer 29.9절 RS6d1·RS6d2 — MainUpsampling·Main, Sandbox
// --renderer-self-test)다. 합성 장면 색·깊이·velocity·노출을 올려 render::TemporalUpscaler를
// 프레임마다 돌리고, 새 history(readback)를 PostTemporalAA.rsf의 CPU float 이식과 대조한다. 한 단계
// 대조다 — CPU는 GPU가 만든 직전 history readback을 입력으로 쓴다(누적 오차 없음). history 표본은
// 수동 bilinear라 분수 위치도 하드웨어 subtexel 오차 없이 대조된다.
// - (a) reset 프레임(history 무시, velocity 없음 — 전부 정적, 노출 없음 — lookup 1).
// - (b) 정지 네 프레임(jitter 번호 1–4, 노출 lookup)과 출력 알파 0.
// - (c) 깊이에 따른 정수 픽셀 카메라 이동(깊이 cross·화면 밖 무시)과 분수 픽셀 이동(Catmull-Rom).
// - (d) 동적 velocity와 antighost(직전 동적·지금 정적 영역은 history를 버린다).
// - (e) preExposure 바뀜 보정.
// - (f) cut 잔상 0: 정상 history와 쓰레기 history(NaN·65504)로 돌린 cut 프레임이 bit 같다.
// - (g) 50%·홀수 비율·150%(downsample)와 출력 크기 바뀜 뒤 history 재사용.
// - (h) 한 그래프의 view 둘(render min ≠ 0, 출력 크기 다름).
// - (i) Main(RS6d2 — Gaussian jitter, render = 출력 크기): reset·정지·분수 이동·동적·antighost.
// - (j) Main + 화면 비율 50%를 후처리 사슬 전체로: history는 render 크기, 출력은 출력 크기.
// 허용: 채널마다 절대 2e-4 + 상대 3/1024(half 저장·float 연산 순서), 알파는 정확히 같다.
// 활성 엔진 셰이더 집합(shaders::ActiveSet)을 쓴다. 실패 수를 돌려준다.
rocks::uint32 RunTemporalAAChecks(const char* name, rocks::graphics::Device& device,
                                  rocks::Allocator& allocator) noexcept;

} // namespace sandbox
