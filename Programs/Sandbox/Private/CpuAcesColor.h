#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Renderer/AcesTransform.h>

// ACES 출력 변환의 CPU 기준이다(Docs/Design/Renderer 51.8.5절 PP5a·51.8.15절 PP5d1). 화면의 값을
// UE 5.8 ACES 셰이더의 순서 그대로 double로 계산한다. 셰이더가 쓰는 묶은 상수(Aces2Constants)를
// 쓰지 않아 상수의 잘못도 드러난다. 색상마다의 표만 AcesTransformTables를 같이 쓴다.
//
// 사용 예:
//   const AcesColor nits = Aces2Display(ap1, display, tables.Texels());
namespace sandbox {

struct AcesColor {
    double c[3];
};

// ACES 2.0은 AP1이 닿는 M이 색역 경계의 1.0001배를 넘을 때만 색역 압축을 건다. 규격의 이 문턱에서는
// 결과가 끊겨 있어(압축하면 경계에 놓이고, 하지 않으면 그대로 남는다) 비율이 문턱에 붙은 색은
// 단정밀도 반올림에 따라 어느 쪽도 된다. 단정밀도에서 비율이 흔들리는 폭이다.
inline constexpr double AcesGamutReachRounding = 1.0e-4;

// 장면 색(선형 AP1, 1 = 100 nit — 배율을 곱한 뒤) → 화면 색(선형 display.output, nit)이다. tables는
// 같은 display로 만든 것이다. reachShift는 색역 압축의 문턱에 더하는 값이다. 0이면 규격대로이고,
// ±AcesGamutReachRounding이면 문턱에 붙은 색이 반대쪽으로 간 답이다.
AcesColor Aces2Display(const AcesColor& scene, const rocks::render::AcesDisplay& display,
                       rocks::Span<const float> tables, double reachShift = 0.0) noexcept;

// 100 nit·sRGB 화면의 색(선형 sRGB, 1 = 100 nit) → 장면 색(선형 AP1, 1 = 100 nit)이다.
AcesColor Aces2SceneFromSdr(const AcesColor& sdr, rocks::Span<const float> tables,
                            double reachShift = 0.0) noexcept;

// ACES 1.3이다. gamutCompression은 [0, 1]이고 결과는 output 색역의 선형 값(nit)이다.
AcesColor Aces1Display(const AcesColor& scene, double gamutCompression,
                       const rocks::render::Aces1ToneCurve& curve,
                       rocks::render::ColorGamut output) noexcept;

} // namespace sandbox
