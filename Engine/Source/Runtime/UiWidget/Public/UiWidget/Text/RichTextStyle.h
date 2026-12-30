#pragma once

#include <Core/Math/Color.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>
#include <UiWidget/Text/WidgetFont.h>
#include <UiWidget/Text/WidgetTypeface.h>

namespace rocks::ui {

// <warning>…</>와 같은 이름 있는 범위의 스타일이다. 위젯(RichTextBlockWidget::SetStyles)과 공유
// 시트(RichTextStyleSheet)가 같은 모양을 쓴다. override*를 끈 항목은 바깥 스타일을 잇는다(중첩은
// 안쪽이 이긴다). 밑줄·취소선은 늘 이 값으로 정한다.
ROCKS_STRUCT()
struct ROCKS_UIWIDGET_API RichTextStyle {
    ROCKS_GENERATED_BODY()

    explicit RichTextStyle(Allocator& allocator) noexcept : name(allocator), font(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Style", Help = "Name the text uses to apply this style.")
    String name;
    // 켜면 바깥 글꼴의 에셋·typeface·자간·기울임을 모두 font로 바꾼다. overrideTypeface와
    // overrideItalic은 그 뒤에 적용한다.
    ROCKS_PROPERTY(Edit, Category = "Style", DisplayName = "Override Font")
    bool overrideFont = false;
    ROCKS_PROPERTY(Edit, Category = "Style", EnableIf = "overrideFont") WidgetFont font;
    ROCKS_PROPERTY(Edit, Category = "Style", DisplayName = "Override Typeface")
    bool overrideTypeface = false;
    ROCKS_PROPERTY(Edit, Category = "Style", EnableIf = "overrideTypeface")
    WidgetTypeface typeface = WidgetTypeface::Regular;
    ROCKS_PROPERTY(Edit, Category = "Style", DisplayName = "Override Italic")
    bool overrideItalic = false;
    // 굵기 쪽 typeface의 기울임 짝을 쓴다(짝이 없는 typeface는 그대로다 — UiToolkit 27.3절).
    ROCKS_PROPERTY(Edit, Category = "Style", EnableIf = "overrideItalic") bool italic = false;
    ROCKS_PROPERTY(Edit, Category = "Style", DisplayName = "Override Font Size")
    bool overrideFontSize = false;
    ROCKS_PROPERTY(Edit, Category = "Style", EnableIf = "overrideFontSize", Min = 0, ExclusiveMin)
    float fontSize = 16;
    // 밑줄과 취소선은 글리프가 없는 공백에도 이어지며 줄바꿈 경계에서 끊긴다.
    ROCKS_PROPERTY(Edit, Category = "Style") bool underline = false;
    ROCKS_PROPERTY(Edit, Category = "Style") bool strikeThrough = false;
    ROCKS_PROPERTY(Edit, Category = "Style", DisplayName = "Override Color")
    bool overrideTint = true;
    ROCKS_PROPERTY(Edit, Category = "Style", DisplayName = "Color", EnableIf = "overrideTint")
    LinearColor tint{1, 1, 1, 1};
};

} // namespace rocks::ui
