#pragma once

#include <UiCore/DrawBatch.h>

// 둥근 상자 셰이더(UiRoundedBox.rsf)의 그리기 값이다(Docs/Design/UiToolkit 14장 5절·45.3절 3항).
// UiLaneRenderer가 둥근 상자 명령을 그릴 때 쓰고, 시험이 배치를 직접 확인한다.
namespace rocks::ui {

// UiRoundedBox.rsf UiRoundedBoxConstants다(루트 상수 80 byte — float4 다섯).
struct UiRoundedBoxConstants {
    // 픽셀 → clip 변환(xy 배율, zw 이동)이다.
    Vec4 screen;
    // (그림자 σ — 0이면 채움 모드, 외곽선 두께, 상자 로컬 크기 x, y)다. 그림자 모드면 상자는
    // 그림자 상자다.
    Vec4 params;
    // 모서리 반경(왼쪽 위부터 시계 방향)이다.
    Vec4 radii;
    // 채움 모드: 외곽선 색(linear)이다. 그림자 모드: (offset.x, offset.y, spread, 0)이다.
    LinearColor outline;
    // 그림자 모드: 원래 상자 반경(덮임을 빼는 상자)이다. 채움 모드는 0이다.
    Vec4 shadowSource;
};

// UiRoundedBoxConstants의 byte 수다(파이프라인 drawConstantBytes — 셰이더 선언과 같아야 한다).
inline constexpr uint32 UiRoundedBoxConstantBytes = 80;
static_assert(sizeof(UiRoundedBoxConstants) == UiRoundedBoxConstantBytes,
              "UiRoundedBoxConstants must match UiRoundedBox.rsf");

// 둥근 상자 명령 하나의 루트 상수를 만든다. screen은 대상의 픽셀 → clip 변환이다.
// command.shadowSigma가 0보다 크면 그림자 모드 값(σ·offset·spread·원래 반경)을 싣고, 아니면
// 채움·외곽선 값을 싣는다.
//
// 사용 예:
//   const UiRoundedBoxConstants rounded = MakeUiRoundedBoxConstants(screen, command);
//   (void)commands.SetDrawConstants(graphics::DrawConstantBytes(rounded));
ROCKS_UIRENDER_API UiRoundedBoxConstants
MakeUiRoundedBoxConstants(const Vec4& screen, const DrawCommand& command) noexcept;

} // namespace rocks::ui
