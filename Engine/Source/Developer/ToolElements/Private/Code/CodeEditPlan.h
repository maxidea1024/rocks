#pragma once

#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <ToolElements/Code/CodeReplacement.h>
#include <ToolElements/Code/CodeSelection.h>

namespace rocks::ui {

// 키 하나가 만드는 편집이다(들여쓰기·줄바꿈·주석 — Docs/Design/UiToolkit 53.13.5절). 문서를 보고
// 계산만 하므로 화면 없이 시험할 수 있다. 적용은 CodeDocument::ReplaceMany가 한 번에 한다.
struct CodeEditPlan {
    explicit CodeEditPlan(Allocator& allocator) noexcept
        : allocator(allocator), text(allocator), replacements(allocator) {
    }

    Allocator& allocator;
    // replacements가 빌려 쓰는 글자다. 조각을 만든 뒤에는 바꾸지 않는다.
    String text;
    // 비었으면 글은 그대로이고 선택만 after가 된다.
    Array<CodeReplacement> replacements;
    // 편집 뒤의 선택이다.
    CodeSelection after{};
};

} // namespace rocks::ui
