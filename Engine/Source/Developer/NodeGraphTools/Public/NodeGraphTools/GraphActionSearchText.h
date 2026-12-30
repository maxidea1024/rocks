#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <NodeGraphTools/GraphActions.h>

// 노드 메뉴 항목의 검색 글이다(Docs/Design/NodeGraph 11.4.7절 GD-V47 — 점수는 GraphActionSearch.h).
namespace rocks::nodegraph {

// 검색 글의 단어 목록이다(UE 검색 글 순서 — 이름, 키워드, 분류).
enum class GraphActionSearchList : uint8 {
    Title = 0,
    Keywords = 1,
    Category = 2
};

inline constexpr uint32 GraphActionSearchListCount = 3;

// 항목 하나의 검색 글이다(UE FEdGraphSchemaAction::UpdateSearchText — 이름·키워드·분류 단어를
// 단순 case folding해 목록 안은 공백 없이 잇고 목록 사이는 줄바꿈). 이름·키워드는 공백, 분류는
// 공백과 세로 막대로 단어를 나눈다(UE는 분류도 공백으로만 나눠 "Math|Float"가 한 단어다 — Rocks는
// 분류 조각마다 시작 일치를 셀 수 있게 나눈다).
class ROCKS_NODEGRAPHTOOLS_API GraphActionSearchText {
public:
    explicit GraphActionSearchText(Allocator& allocator) noexcept
        : text_(allocator),
          words_{Array<Range>(allocator), Array<Range>(allocator), Array<Range>(allocator)} {
    }

    // entry의 글로 다시 만든다. 오류: 잘못된 UTF-8 InvalidArgument, 할당 실패(둘 다 글은 빈다).
    Result<void> Build(const GraphActionEntry& entry) noexcept;

    // 검색 글 전체다(모든 검색어가 들어 있어야 보인다).
    StringView Text() const noexcept {
        return text_.View();
    }

    usize WordCount(GraphActionSearchList list) const noexcept {
        return words_[static_cast<uint32>(list)].Size();
    }

    // list의 index번째 단어다(index < WordCount).
    StringView Word(GraphActionSearchList list, usize index) const noexcept;

private:
    struct Range {
        usize start = 0;
        usize size = 0;
    };

    Result<void> AddWords(GraphActionSearchList list, StringView source,
                          bool splitCategory) noexcept;

    String text_;
    Array<Range> words_[GraphActionSearchListCount];
};

} // namespace rocks::nodegraph
