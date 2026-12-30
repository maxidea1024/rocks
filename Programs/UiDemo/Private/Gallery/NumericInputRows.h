#pragma once

#include "GalleryGrid.h"

#include <UiFramework/Controls/SpinBox.h>
#include <UiFramework/Controls/VectorInputBox.h>

// 위젯 탭 "Numeric Input" 묶음이다(Docs/Design/UiToolkit 24.8절 — UE 갤러리 Spin Box 행 자리).
// 정수·실수·슬라이더 범위·지수·단위 스핀, 글자 레이블 입력 칸, 축 색 벡터, 여러 값 미정, 토글,
// 비율 고정 벡터를 행마다 두고, 값은 옆 레이블에 보인다.
namespace rocks::ui::gallery {

// self-test가 끌기·글자 입력을 해 보는 견본이다(24.8절).
struct NumericInputSamples {
    // 끌면 값이 커지는지 보는 정수 스핀이다.
    SharedPtr<SpinBox> integer;
    // "10+5*2"를 쳐서 20이 되는지 보는 실수 스핀이다.
    SharedPtr<SpinBox> decimal;
    // 비율 고정 벡터다.
    SharedPtr<VectorInputBox> constrained;
};

void AddNumericInputRows(GalleryContext& context, GalleryGrid& rows, BuildStatus& status,
                         NumericInputSamples& samples) noexcept;

} // namespace rocks::ui::gallery
