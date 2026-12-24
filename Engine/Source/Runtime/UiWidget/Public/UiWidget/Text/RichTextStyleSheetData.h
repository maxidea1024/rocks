#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <UiWidget/Text/RichTextStyle.h>

namespace rocks::ui {

// 스타일 시트의 바뀌지 않는 자료다(Docs/Design/UiToolkit/53-Ut6Completion/53.09-Uh4Design.ko.md
// 53.9.2절 3항). 에셋 객체와 따로 살아서, 시트 에셋을 놓거나 다시 읽어도 쓰던 위젯은 그대로다. 여러
// 위젯이 SharedPtr로 함께 쓴다.
//
// 사용 예(코드로 시트를 만들어 위젯 둘이 나눠 쓴다):
//   auto sheet = RichTextStyleSheetData::TryCreate(styles.View(), allocator);
//   (void)title->SetStyleSheet(sheet.Value());
//   (void)body->SetStyleSheet(sheet.Value());
class ROCKS_UIWIDGET_API RichTextStyleSheetData final {
public:
    // 태그 없는 글자의 기본 스타일 이름이다(UE DefaultStyleName).
    static constexpr StringView DefaultStyleName = "Default";

    explicit RichTextStyleSheetData(Allocator& allocator) noexcept : styles_(allocator) {
    }

    // styles를 복사해 만든다. 끈 항목의 값은 검사하지 않는다. 오류: 빈 이름·유한하지 않은
    // 색(overrideTint)·0 이하이거나 유한하지 않은 글자 크기(overrideFontSize) InvalidArgument, 같은
    // 이름 둘 AlreadyExists, 할당 실패는 그 오류.
    static Result<SharedPtr<const RichTextStyleSheetData>>
    TryCreate(Span<const RichTextStyle> styles, Allocator& allocator) noexcept;

    // 적은 순서 그대로다.
    Span<const RichTextStyle> Styles() const noexcept {
        return styles_.View();
    }

    // 이름이 Default인 스타일이다(없으면 null). 수명: 이 자료가 사는 동안.
    const RichTextStyle* DefaultStyle() const noexcept;

private:
    Array<RichTextStyle> styles_;
};

} // namespace rocks::ui
