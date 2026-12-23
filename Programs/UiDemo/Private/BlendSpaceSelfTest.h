#pragma once

#include <UiCore/Rendering/UiRenderer.h>

namespace rocks::ui {

// 감마·선형 혼합 공간 픽셀 self-test다(Docs/Design/UiToolkit 53.8절 7항). 실제 장치에서 그려 읽은
// byte를 CPU에서 따로 구한 값과 견준다: 반투명이 부호화된 값으로 섞임(선형 타깃은 선형 값으로),
// 불투명 0–255가 그대로임(단색·둥근 상자·선·이미지), 감마·선형 타깃을 이미지로 그려도 원래
// 값임(끌기 미리보기·장면 텍스처), 보관 표면을 거친 결과와 바로 그린 결과가 같음, 색 선택기의
// 그려진 색이 고른 색과 같음. 통과하면 0, 아니면 310–317이고 원인은 Error 로그에 있다.
int VerifyBlendSpaces(Allocator& allocator, UiRenderer& renderer) noexcept;

} // namespace rocks::ui
