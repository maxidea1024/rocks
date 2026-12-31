#pragma once

#include "FontIssueNotes.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Font/FontIssue.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class ObjectRegistry;
struct ObjectAccessContext;
struct PrebakedFontData;

} // namespace rocks

namespace rocks::editor {

// 미리 구운 글꼴의 검사 결과를 페이지마다 모은 것이다(Docs/Design/Font 17.10절의 표). 문자의 잘못은
// 그 문자가 있는 페이지에 보이고, 같은 까닭은 한 줄에 수를 적는다.
//
// 사용 예:
//   FontPageIssues notes(allocator);
//   if (auto done = CollectFontPageIssues(issues.View(), font.prebaked, notes); !done) { ... }
//   (void)marker->Show(notes.pages[page]);
struct FontPageIssues {
    explicit FontPageIssues(Allocator& allocator) noexcept : pages(allocator) {
    }

    // 페이지와 같은 차례와 수다.
    Array<FontIssueNotes> pages;
    // 어느 페이지인지 모르는 것이다(Texture Pages 맨 위의 한 줄).
    FontIssueNotes general{};
    // 구운 뒤 손질한 페이지가 있다. 다시 구우면 손질이 사라진다.
    bool hasEditedPages = false;
};

// issues(ValidateFont의 결과) 가운데 페이지에 보일 것을 모은다. data는 그 글꼴의 것이다. 오류: 할당
// 실패.
Result<void> CollectFontPageIssues(Span<const FontIssue> issues, const PrebakedFontData& data,
                                   FontPageIssues& out) noexcept;

// font(Font 에셋)를 지금 검사해 페이지에 보일 것을 모은다. 오류: font의 조회와 검사의 오류, 할당
// 실패.
Result<void> ReadFontPageIssues(ObjectRegistry& registry, const ObjectAccessContext& access,
                                ObjectHandle font, FontPageIssues& out) noexcept;

} // namespace rocks::editor
