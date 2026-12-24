#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <ToolElements/Code/CFamilyTokenizer.h>
#include <ToolElements/Code/CodeDocument.h>

// 코드 편집 요소 시험들이 함께 쓰는 도구다(Docs/Design/UiToolkit 53.13.8절).

namespace rocks::ui::code_tests {

inline constexpr StringView SampleKeywords[] = {"return", "if", "else", "for"};
inline constexpr StringView SampleTypes[] = {"int", "float", "void"};

inline SharedPtr<CFamilyTokenizer> MakeTokenizer(Allocator& allocator) noexcept {
    auto made = SharedPtr<CFamilyTokenizer>::TryMake(allocator, allocator);
    if (!made || !made.Value()->Initialize({.keywords = SampleKeywords, .types = SampleTypes})) {
        CHECK(false);
        return {};
    }

    return Move(made.Value());
}

inline bool TextIs(const CodeDocument& document, StringView expected) noexcept {
    SystemAllocator allocator;
    String text(allocator);
    return document.CopyText(text) && text.View() == expected;
}

// 편집 전 선택을 신경 쓰지 않는 시험의 편집이다.
inline Result<CodePosition> Edit(CodeDocument& document, const CodeRange& range, StringView text,
                                 CodeEditKind kind = CodeEditKind::Separate) noexcept {
    return document.Replace(range, text, CodeSelection::At(range.begin), kind);
}

inline Result<CodePosition> Type(CodeDocument& document, CodePosition at,
                                 StringView text) noexcept {
    return Edit(document, {at, at}, text, CodeEditKind::Typing);
}

} // namespace rocks::ui::code_tests
