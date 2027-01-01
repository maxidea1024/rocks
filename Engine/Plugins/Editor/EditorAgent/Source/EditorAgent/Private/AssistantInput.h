#pragma once

#include "AssistantStyle.h"

#include "AssistantParts.h"

#include <Core/Memory/SharedPtr.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>
#include <UiCore/Element.h>

namespace rocks::ui {

class EditableText;
class EditableTextBox;

} // namespace rocks::ui

namespace rocks::editor {

// 바탕 없는 여러 줄 편집 칸이다. 글이 늘면 AssistantStyle::ComposerLines줄까지 커지고, 그 뒤는
// 안에서 스크롤한다.
class AssistantInput final : public ui::Element {
    ROCKS_UI_ELEMENT(AssistantInput, Element)

public:
    // 지금 쓰는 @ 낱말이다. 자리는 바이트다.
    struct Word {
        usize begin = 0; // @의 자리
        usize end = 0;   // caret의 자리
        bool found = false;
    };

    explicit AssistantInput(Allocator& allocator) noexcept;
    ~AssistantInput() noexcept override;

    Result<void> Build(AssistantParts& parts) noexcept;

    ui::EditableText& Editor() const noexcept;
    StringView Text() const noexcept;
    // 글을 바꾸고 caret을 끝에 둔다.
    Result<void> SetText(StringView text) noexcept;
    // [begin, end)를 text로 바꾸고 caret을 그 끝에 둔다.
    Result<void> Replace(usize begin, usize end, StringView text) noexcept;
    // caret 앞의 @로 시작하는 낱말이다. @ 앞은 처음이거나 빈칸이어야 한다(메일 주소가 아니다).
    Word MentionWord() const noexcept;

    // 이만큼 커지고 그 뒤는 안에서 스크롤한다.
    void SetMaxLines(usize lines) noexcept;
    usize MaxLines() const noexcept {
        return maxLines_;
    }

    float LineHeight() const noexcept;
    // 마지막 MeasureForWidth가 낸 높이다.
    float MeasuredHeight() const noexcept {
        return measuredHeight_;
    }

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Vec2 MeasureForWidth(float width) noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    SharedPtr<ui::Element> FocusDelegate() const noexcept override;

private:
    float HeightFor(float width) const noexcept;

    Allocator& allocator_;
    SharedPtr<ui::EditableTextBox> box_;
    float arrangedHeight_ = 0;
    float measuredHeight_ = 0;
    usize maxLines_ = AssistantStyle::ComposerLines;
};

} // namespace rocks::editor
