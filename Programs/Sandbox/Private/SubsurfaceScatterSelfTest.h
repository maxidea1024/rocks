#pragma once

#include <Core/Memory/Allocator.h>
#include <Graphics/Device.h>

namespace sandbox {

// 화면 공간 산란 합성 self-test(Docs/Design/Renderer 32.8.4절 RS9b3b 리뷰 반영 — Sandbox
// --renderer-self-test)다. 장면 I는 UE 기본 배율에서 커널이 1픽셀 안이라 커널 모양이 화면에
// 드러나지 않는다. 그래서 합성 입력을 올려 타일 분류·setup·분리형 pass(RendererGpu와 같은 공개
// 함수)만 돌린다:
// - 장면 색: 사분면 계단(가로 경계 x = 48, 세로 경계 y = 32 — 밝기 4배), 알파 = 휘도(확산 몫 1).
// - 깊이 100(device Z 0.01, 변환 (0, 0, 1, 0)), GBuffer B: 아래 띠(y ≥ 56) DefaultLit, 나머지
//   SubsurfaceProfile, GBuffer D: profile 행 0·opacity 1, atlas: 기본 profile 행 64개.
// - SSSScaleX는 커널 마지막 표본이 FullRes 10픽셀에 닿게 고른다(SSSScaleZ = SSSScaleX × 6).
// 단언(FullRes·HalfRes): 단계별 CPU 기준(Renderer/SubsurfaceSeparable.h — 가로 입력은 GPU Setup,
// 세로 입력은 GPU SubpassOne) 4/255 + 3%, 타일 밖 0, 대조 허용을 넘게 바뀐 픽셀 수(비공허 — 커널이
// 여러 픽셀에 걸친다), FullRes 가로 경계의 번짐 폭이 커널 표에서 직접 낸 감지 거리와 1픽셀
// 안(척도 — CPU 기준의 픽셀 반복과 다른 계산: 표본 거리 × 가중 크기)이다. 활성 엔진 셰이더
// 집합에 Deferred 타입이 없으면 NOT RUN이다. 실패 수를 돌려준다.
rocks::uint32 RunSubsurfaceScatterChecks(const char* name, rocks::graphics::Device& device,
                                         rocks::Allocator& allocator) noexcept;

} // namespace sandbox
