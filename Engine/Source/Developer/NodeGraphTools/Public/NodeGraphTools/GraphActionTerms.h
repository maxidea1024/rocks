#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>

// 노드 메뉴 검색어 목록이다(Docs/Design/NodeGraph 11.4.7절 GD-V47 — 점수는 GraphActionSearch.h).
namespace rocks::nodegraph {

// 검색어 목록이다(UE ScoreAndAddActions — 앞뒤 공백을 지우고 공백으로 나눠 소문자로).
class ROCKS_NODEGRAPHTOOLS_API GraphActionTerms {
public:
    explicit GraphActionTerms(Allocator& allocator) noexcept : text_(allocator), terms_(allocator) {
    }

    // filter를 공백(ASCII space·tab·줄바꿈)으로 나눠 단순 case folding한 검색어로 바꾼다(이전
    // 내용은 버린다). 오류: 잘못된 UTF-8 InvalidArgument, 할당 실패(둘 다 목록은 빈다).
    Result<void> Parse(StringView filter) noexcept;

    usize Count() const noexcept {
        return terms_.Size();
    }

    bool IsEmpty() const noexcept {
        return terms_.IsEmpty();
    }

    // index번째 검색어다(index < Count). 다음 Parse까지 유효하다.
    StringView Term(usize index) const noexcept;

private:
    struct Range {
        usize start = 0;
        usize size = 0;
    };

    String text_;
    Array<Range> terms_;
};

} // namespace rocks::nodegraph
