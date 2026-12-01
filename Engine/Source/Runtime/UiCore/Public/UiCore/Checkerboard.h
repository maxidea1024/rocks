#pragma once

#include <UiCore/PaintList.h>

namespace rocks::ui {

// 알파 배경 체크무늬다(Docs/Design/UiToolkit 25.2절 — UE "ColorPicker.AlphaBackground"·
// "RoundedAlphaBackground", Checker.png 16×16 타일). 타일 brush가 없어 밝은 바탕 하나 위에 어두운
// 칸만 기록한다. 칸 크기와 두 색은 Rocks 값이다(UE 그림이 로컬 클론에 없다).
inline constexpr float CheckerCellSize = 8.0f;
// sRGB #6E6E6E·#4A4A4A다.
inline constexpr Color CheckerLightSrgb{0x6E, 0x6E, 0x6E, 0xFF};
inline constexpr Color CheckerDarkSrgb{0x4A, 0x4A, 0x4A, 0xFF};

// geometry 크기의 체크무늬를 기록한다. cornerRadius가 0이 아니면 바탕과 칸이 모두 전체 크기의 둥근
// 상자 UV 구간이라 모서리가 맞고 한 명령으로 묶인다. 크기·반경이 유한하지 않거나 음수면
// InvalidArgument, 기록 실패는 그 오류다.
//
// 사용 예:
//   (void)PaintCheckerboard(list, GetGeometry(), {4, 4, 4, 4}, layer);
ROCKS_UICORE_API Result<void> PaintCheckerboard(PaintList& list, const Geometry& geometry,
                                                Vec4 cornerRadius, int32 layer) noexcept;

} // namespace rocks::ui
