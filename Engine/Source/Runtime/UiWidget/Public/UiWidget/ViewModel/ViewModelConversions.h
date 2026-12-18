#pragma once

#include <Localization/Text.h>
#include <Meta/Annotations.h>
#include <UiWidget/Core/WidgetVisibility.h>
#include <UiWidget/ViewModel/ViewModelConversionLibrary.h>

namespace rocks::ui {

// UiWidget 기본 변환 모음이다(53.5.3절 7항 — UE UMVVMConversionLibrary의 자주 쓰는 것). 결합
// 변환으로 늘 쓸 수 있다. 목록은 쓰는 곳이 생기면 늘린다.
ROCKS_CLASS()
class ROCKS_UIWIDGET_API ViewModelConversions : public ViewModelConversionLibrary {
    ROCKS_GENERATED_BODY()

public:
    explicit ViewModelConversions(Allocator& allocator) noexcept;

    // 참·거짓을 뒤집는다(예: busy → enabled).
    ROCKS_FUNCTION(Pure) static bool Not(bool value) noexcept;
    // value가 참이면 whenTrue, 아니면 whenFalse다(예: alive → Visible·Collapsed).
    ROCKS_FUNCTION(Pure)
    static WidgetVisibility BoolToVisibility(bool value, WidgetVisibility whenTrue,
                                             WidgetVisibility whenFalse) noexcept;
    // 정수 문구다(locale 독립 10진 — Text::Integer).
    ROCKS_FUNCTION(Pure) static Text IntToText(int32 value) noexcept;
    // 실수 문구다(언어별 숫자 표기 — Text::Format 숫자 인자).
    ROCKS_FUNCTION(Pure) static Text FloatToText(float value) noexcept;
};

} // namespace rocks::ui
