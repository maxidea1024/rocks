#pragma once

#include <Core/Text/StringView.h>

namespace rocks {

// Find/Replace의 찾는 조건이다(Docs/Design/MeshEditor 17.12절 MX9h1 4). 대소문자를 가리지 않으면
// ASCII만 접는다(Name과 같다).
//
// 사용 예:
//   const NameMatch match{.find = "Smile"};
//   match.Matches("smile_left");   // 참
//   NameMatch{.find = "Smile", .wholeWord = true}.Matches("smile_left");   // 거짓
struct ROCKS_ANIMATIONTOOLS_API NameMatch {
    // 찾는 글이다. 비면 아무것도 맞지 않는다.
    StringView find{};
    bool matchCase = false;
    // 이름 전체가 같아야 한다.
    bool wholeWord = false;

    bool Matches(StringView name) const noexcept;
    StringComparison Comparison() const noexcept {
        return matchCase ? StringComparison::CaseSensitive : StringComparison::IgnoreAsciiCase;
    }
};

} // namespace rocks
