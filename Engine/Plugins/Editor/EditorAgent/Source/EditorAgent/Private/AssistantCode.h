#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <UiFramework/Text/RichText/RichTextColorRange.h>

namespace rocks::editor {

// 도구의 입력과 결과, 답의 코드 블록을 읽기 좋게 하는 도구다. 상태는 없다
// (Docs/Design/EditorAgent/01-AssistantPanel 1.11절).
struct AssistantCode {
    // language의 구문 색 구간을 colors에 더한다. 모르는 언어면 성공이고 구간이 없다.
    static Result<void> Colorize(StringView language, StringView code,
                                 Array<ui::RichTextColorRange>& colors) noexcept;
    // 객체나 배열로 시작하고 JSON에 없는 글자가 없는지다. 뒤가 잘린 JSON도 참이다.
    static Result<bool> LooksLikeJson(Allocator& allocator, StringView text) noexcept;
    // LooksLikeJson인 글을 줄을 나눠 out에 담는다. 값만 든 짧은 객체와 배열은 한 줄로 둔다. 값의
    // 글자는 바꾸지 않는다. 뒤가 잘렸으면 있는 데까지 나눈다. out은 비우고 시작한다.
    static Result<void> FormatJson(StringView text, String& out) noexcept;
};

} // namespace rocks::editor
