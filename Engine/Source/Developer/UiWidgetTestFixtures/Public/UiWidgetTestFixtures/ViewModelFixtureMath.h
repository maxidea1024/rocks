#pragma once

#include <Meta/Annotations.h>
#include <UiWidget/ViewModel/ViewModelConversionLibrary.h>

namespace rocks::ui_widget_fixture {

// ViewModel 변환 함수 시험 모음이다(Docs/Design/UiToolkit 53.5.3절 7항). Sum·Scale은 허용
// 함수(Static·Pure)이고 Twice·Touch는 Pure가 아니라 Pure 검사에서 거절되는 사례다(Touch는 반환이
// 없다 — Pure void는 MetaCompiler가 막는다).
ROCKS_CLASS()
class ViewModelFixtureMath : public ui::ViewModelConversionLibrary {
    ROCKS_GENERATED_BODY()

public:
    explicit ViewModelFixtureMath(Allocator& allocator) noexcept
        : ui::ViewModelConversionLibrary(allocator) {
    }

    ROCKS_FUNCTION(Pure) static float Sum(float left, float right) noexcept {
        return left + right;
    }

    ROCKS_FUNCTION(Pure) static float Scale(float value, float factor) noexcept {
        return value * factor;
    }

    ROCKS_FUNCTION() static float Twice(float value) noexcept {
        return value * 2;
    }

    ROCKS_FUNCTION() static void Touch(float value) noexcept {
        static_cast<void>(value);
    }
};

} // namespace rocks::ui_widget_fixture
