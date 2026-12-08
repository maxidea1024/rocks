#pragma once

#include <Core/Memory/Allocator.h>
#include <Graphics/Device.h>

namespace sandbox {

// sky light capture self-test(Docs/Design/Renderer 30.2절 RS7a1, Sandbox --renderer-self-test)다.
// 대기 LUT를 만들고 render::AddSkyLightCapturePasses를 돌려 capture·convolved cube와 irradiance
// 버퍼를 읽는다.
// - (a) capture 성질: 유한(half 범위)·음수 없음, 하늘이 밝다, 태양 texel(원반이 있으면 덮는다)이
// 이웃보다
//   크게 밝지 않다(원반 없음).
// - (b) view 상수(preExposure·카메라)를 바꿔도 cube·SH가 bit 같다, capture 노출 2배면 cube가 2배다.
// - (c) capture 위치: 고도를 바꾸면 cube가 바뀐다.
// - (d) 대기 위 안개(CPU EvaluateHeightFog — dst = rgb·노출 + 하늘 × a)와 아래 반구 비율 0.25.
// - (e) 1024 cube의 필터 복사 경로(mip 0 = capture), 축소·필터·SH: GPU가 만든 앞 단계 readback을
// 입력으로
//   CPU가 같은 식(point cube 표본 — 면 선택·가까운 texel·가까운 mip)을 계산해 대조한다. 경계
//   동점(면· texel·mip)은 후보를 모두 읽어 중간값을 기대값으로, 반폭 × 가중 합을 허용오차에 더한다.
// 활성 엔진 셰이더 집합을 쓴다. 실패 수를 돌려준다.
rocks::uint32 RunSkyLightChecks(const char* name, rocks::graphics::Device& device,
                                rocks::Allocator& allocator) noexcept;

} // namespace sandbox
