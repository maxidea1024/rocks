#pragma once

#include <Core/Containers/Array.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <ToolElements/Code/CodeChange.h>
#include <ToolElements/Code/CodeRange.h>
#include <ToolElements/Code/CodeSearchOptions.h>

namespace rocks::ui {

class CodeDocument;

// 문서에서 같은 글을 모두 찾아 둔다(Docs/Design/UiToolkit 53.13.6절). 찾는 글이 바뀌면 문서 전체를,
// 편집하면 바뀐 줄만 훑는다. 화면 없이 쓸 수 있다.
//
//   - 찾는 글은 한 줄이다.
//   - 자리는 문서 순서이고 서로 겹치지 않는다("aaa"에서 "aa"는 한 번).
//   - 쓰는 쪽이 문서의 변경을 OnChanged로 전한다.
//
// 사용 예:
//   CodeSearch search(allocator, document);
//   (void)search.Set("rock", {.wholeWord = true});
//   for (usize i = 0; i < search.Count(); ++i) { Mark(search.Match(i)); }
class ROCKS_TOOLELEMENTS_API CodeSearch {
public:
    CodeSearch(Allocator& allocator, const CodeDocument& document) noexcept;

    // 찾는 글과 방식을 바꾸고 다시 찾는다. 빈 글이면 찾은 자리가 없다. 줄바꿈이 들었으면
    // InvalidArgument이고 전과 같다. 할당에 실패하면 그 오류이고 찾은 자리가 없다.
    Result<void> Set(StringView query, CodeSearchOptions options) noexcept;
    StringView Query() const noexcept;
    const CodeSearchOptions& Options() const noexcept;

    void OnChanged(const CodeChange& change) noexcept;
    // OnChanged가 미룬 것이 있으면 문서 전체를 다시 찾는다. 한 번에 아주 많은 곳을 바꿨거나
    // 메모리가 모자랐을 때이고, 그동안 찾은 자리는 비어 있다. 편집을 마친 뒤 읽기 전에 부른다.
    Result<void> Update() noexcept;

    usize Count() const noexcept;
    CodeRange Match(usize index) const noexcept;
    // position이나 그 뒤에서 시작하는 첫 자리다. 없으면 Count()다.
    usize FirstFrom(CodePosition position) const noexcept;
    // range와 똑같은 자리의 번호다.
    Optional<usize> IndexOf(const CodeRange& range) const noexcept;

private:
    Result<void> Scan(usize firstLine, usize lines, Array<CodePosition>& out) const noexcept;
    bool IsWhole(StringView line, usize begin) const noexcept;

    Allocator& allocator_;
    const CodeDocument& document_;
    String query_;
    CodeSearchOptions options_{};
    // 찾은 자리의 시작이다. 길이는 모두 query_와 같다.
    Array<CodePosition> begins_;
    // 마지막 Update 뒤로 편집이 옮긴 자리의 수다.
    usize moved_ = 0;
    bool rescan_ = false;
};

} // namespace rocks::ui
