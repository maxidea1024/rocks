#pragma once

#include "CompositeFontView.h"

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Font/FontIssue.h>
#include <Localization/Text.h>

namespace rocks::editor {

// Font의 검사 결과가 보일 칸이다(Docs/Design/Font 17.10절의 표).
enum class FontIssueCell : uint8 {
    // typeface의 머리글이다.
    Family,
    // entry 칸이다. item은 그 번호다.
    Entry,
    Scaling,
    // 문자 구간 칸이다. item은 그 번호다.
    Range,
    Cultures,
    // Details의 행이다.
    Details,
    // Texture Pages의 페이지다.
    Page,
    // Texture Pages 맨 위의 한 줄이다.
    Pages,
};

// issue가 보일 칸이다.
FontIssueCell CellOfFontIssue(const FontIssue& issue) noexcept;

// 칸 하나에 보일 까닭이다. 여럿이면 줄마다 하나다.
struct FontIssueNotes {
    Text text{};
    // 거짓이면 알림만 있다(노란색).
    bool hasError = false;

    bool IsEmpty() const noexcept {
        return text.IsEmpty();
    }

    // 까닭 하나를 끝에 더한다. 문구를 만들지 못하면(메모리 부족) 앞의 것만 남는다.
    void Add(const Text& reason, bool isError) noexcept;
};

// issues 가운데 family의 cell에 보일 것을 모은다. 같은 까닭은 한 번만 적는다. item은 Entry와
// Range에만 쓴다.
//
// 사용 예:
//   const FontIssueNotes notes = CollectFontIssues(issues, family.ref, FontIssueCell::Entry,
//   index); if (!notes.IsEmpty()) { ... }
FontIssueNotes CollectFontIssues(Span<const FontIssue> issues, const FontFamilyRef& family,
                                 FontIssueCell cell, uint32 item = 0) noexcept;

} // namespace rocks::editor
