#pragma once

#include <Base/Types.h>
#include <Core/Text/StringView.h>

namespace rocks {

// 글꼴의 페이지 텍스처를 쓸 수 없는 까닭이다(Docs/Design/MaterialSystem 6.15절).
enum class FontPageIssue : uint8 {
    None,
    // 글꼴이 없다.
    MissingFont,
    // 문자를 그때그때 그리는 글꼴이다. 페이지 텍스처가 없다.
    NotPrebaked,
    // 페이지 번호가 음수이거나 페이지 수 이상이다.
    PageOutOfRange,
    // 페이지의 텍스처 칸이 비었다. 글꼴을 다시 임포트해야 한다.
    MissingPage
};

// issue를 설명하는 영어 구절이다(Log용). None이면 빈 문자열이다.
ROCKS_MATERIAL_API StringView FontPageIssueText(FontPageIssue issue) noexcept;

} // namespace rocks
