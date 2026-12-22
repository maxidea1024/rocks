#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>

// ACES 출력 변환의 CPU 기준이다(Docs/Design/Renderer 51.8.5절 PP5a). SDR sRGB 화면(100 nit)의 값을
// UE 5.8 ACES 셰이더의 순서 그대로 double로 계산한다. 셰이더가 쓰는 묶은 상수(Aces2Constants)를
// 쓰지 않아 상수의 잘못도 드러난다. 색상마다의 표만 AcesTransformTables를 같이 쓴다.
//
// 사용 예:
//   const AcesColor nits = Aces2Display(ap1, tables.Texels());
namespace sandbox {

struct AcesColor {
    double c[3];
};

// 장면 색(선형 AP1, 1 = 100 nit — 배율을 곱한 뒤) → 화면 색(선형 sRGB, nit)이다.
AcesColor Aces2Display(const AcesColor& scene, rocks::Span<const float> tables) noexcept;

// ACES 1.3이다. gamutCompression은 [0, 1]이다.
AcesColor Aces1Display(const AcesColor& scene, double gamutCompression) noexcept;

} // namespace sandbox
