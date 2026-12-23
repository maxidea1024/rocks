#pragma once

#include <Core/Result.h>

namespace rocks::ui {

// 색각 종류다(UE EColorVisionDeficiency — 값 순서도 같다).
enum class ColorVisionType : uint8 {
    // 보통 색각. 아무것도 바꾸지 않는다.
    Normal,
    // 녹색약·녹색맹.
    Deuteranope,
    // 적색약·적색맹.
    Protanope,
    // 청색약·청색맹.
    Tritanope,
    Count
};

// 색각 보정·흉내 설정이다(Docs/Design/Renderer 51.8.8절, UE FSlateRenderer::
// SetColorVisionDeficiencyType). correct가 거짓이면 그 색각으로 보이는 화면을 흉내 낸다.
struct ColorVisionSettings {
    ColorVisionType type = ColorVisionType::Normal;
    // 심각도 0–1이다. 0.1 단위로 내림한다(0.1보다 작으면 아무것도 바꾸지 않는다).
    float severity = 0.0f;
    // 구분하기 어려운 색을 구분되는 색으로 옮긴다.
    bool correct = false;
    // 보정한 화면을 그 색각으로 다시 흉내 낸다(보정이 잘 되는지 볼 때 — correct일 때만 쓴다).
    bool showCorrection = false;

    bool operator==(const ColorVisionSettings&) const noexcept = default;
};

// 색에 곱하는 3 × 3 행렬이다. 결과 채널 r = Σ m[r][c] × 색[c]이고 색은 sRGB로 부호화한 값이다.
struct ColorVisionMatrix {
    float m[3][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
};

// settings를 쓸 수 있는 값으로 고친다: 심각도를 0–1로 자른다. 실패: 모르는 종류나 NaN 심각도는
// InvalidArgument다.
ROCKS_UICORE_API Result<ColorVisionSettings>
NormalizeColorVision(const ColorVisionSettings& settings) noexcept;

// 화면이 바뀌는 설정인지다(보통 색각이거나 심각도 칸이 0이면 거짓).
ROCKS_UICORE_API bool ColorVisionChangesImage(const ColorVisionSettings& settings) noexcept;

// settings의 행렬이다. NormalizeColorVision을 거친 값을 준다. ColorVisionChangesImage가 거짓이면
// 단위 행렬이다. 결과가 0–1을 넘을 수 있으므로 곱한 뒤 자른다.
//
// 사용 예:
//   const ColorVisionMatrix matrix = MakeColorVisionMatrix(
//       {ColorVisionType::Deuteranope, 1.0f, true, false});   // 녹색맹 보정
ROCKS_UICORE_API ColorVisionMatrix
MakeColorVisionMatrix(const ColorVisionSettings& settings) noexcept;

} // namespace rocks::ui
