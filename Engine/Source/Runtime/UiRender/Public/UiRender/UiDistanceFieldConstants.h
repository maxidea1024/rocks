#pragma once

#include <UiCore/DrawBatch.h>

// 거리장 글자 셰이더(UiDistanceFieldText.rsf)의 그리기 값이다(Docs/Design/UiToolkit 49.2절 UO1a —
// UE ElementBatcher 3586–3599행 ShaderParams·ShaderParams2). UiLaneRenderer가 거리장 명령을 그릴 때
// 쓰고, 시험이 값을 직접 확인한다.
namespace rocks::ui {

// UiDistanceFieldText.rsf UiDistanceFieldConstants다(루트 상수 48 byte — float4 셋).
struct UiDistanceFieldConstants {
    // 픽셀 → clip 변환(xy 배율, zw 이동)이다.
    Vec4 screen;
    // (0.5 × pixelSpread, 0.5 × pixelSpread, bias, emSpread)다. 셰이더가 xy를 글리프 페이지 크기로
    // 나눈다(UE는 CPU가 나눈다 — 렌더러는 페이지 크기를 모른다).
    Vec4 params;
    // (채널 선택, 0, 0, 0)이다. x는 multichannel이면 1(MTSDF의 실제 거리 채널 a), 아니면 0(R8의
    // r)이다(UE ShaderParams2.x — Msdf 모드는 읽지 않는다).
    Vec4 params2;
};

// UiDistanceFieldConstants의 byte 수다(파이프라인 drawConstantBytes — 셰이더 선언과 같아야 한다).
inline constexpr uint32 UiDistanceFieldConstantBytes = 48;
static_assert(sizeof(UiDistanceFieldConstants) == UiDistanceFieldConstantBytes,
              "UiDistanceFieldConstants must match UiDistanceFieldText.rsf");

// 거리장 명령 하나의 루트 상수를 만든다. screen은 대상의 픽셀 → clip 변환이다.
// command.distanceField 값은 PaintList가 기록할 때 검사했으므로 다시 보지 않는다(mode가 None인
// 명령에는 부르지 않는다).
//
// 사용 예:
//   const UiDistanceFieldConstants field = MakeUiDistanceFieldConstants(screen, command);
//   (void)commands.SetDrawConstants(graphics::DrawConstantBytes(field));
ROCKS_UIRENDER_API UiDistanceFieldConstants
MakeUiDistanceFieldConstants(const Vec4& screen, const DrawCommand& command) noexcept;

} // namespace rocks::ui
