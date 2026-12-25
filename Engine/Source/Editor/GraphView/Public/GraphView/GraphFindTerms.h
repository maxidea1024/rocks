#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

// 찾기가 견주는 글이다(Docs/Design/NodeGraph 11.4.14절 GD-V113). 넣은 조각마다 공백을 빼고 소문자로
// 바꿔 이어 둔다. 조각 사이는 이어지지 않으므로 두 조각에 걸친 글은 맞지 않는다.
class ROCKS_GRAPHVIEW_API GraphFindText {
public:
    explicit GraphFindText(Allocator& allocator) noexcept : text_(allocator) {
    }

    // 조각 하나를 넣는다. 오류: 잘못된 UTF-8 InvalidArgument, 할당 실패.
    Result<void> Add(StringView part) noexcept;
    // 다른 글의 조각을 모두 잇는다. 오류: 할당 실패.
    Result<void> Append(const GraphFindText& other) noexcept {
        return text_.TryAppend(other.text_.View());
    }

    void Clear() noexcept {
        text_.Clear();
    }

    StringView View() const noexcept {
        return text_.View();
    }

private:
    String text_;
};

// 그래프 찾기의 검색어다(GD-V113 — UE SFindInMaterial::InitiateSearch). 공백으로 나눈 낱말이 모두
// 들어 있어야 맞는다. 따옴표로 묶은 부분은 한 낱말이고 안의 공백은 뺀다. 대소문자는 가리지 않는다.
//
// 사용 예:
//   GraphFindTerms terms(allocator);
//   if (auto parsed = terms.Parse("\"base color\" 0.5"); !parsed) { ... }
//   GraphFindText text(allocator);
//   if (auto added = text.Add("BaseColor"); !added) { ... }
//   const bool found = terms.Matches(text);
class ROCKS_GRAPHVIEW_API GraphFindTerms {
public:
    explicit GraphFindTerms(Allocator& allocator) noexcept : text_(allocator), terms_(allocator) {
    }

    // 검색어를 바꾼다(이전 내용은 버린다). 오류: 잘못된 UTF-8 InvalidArgument, 할당 실패(둘 다
    // 목록은 빈다).
    Result<void> Parse(StringView search) noexcept;

    bool IsEmpty() const noexcept {
        return terms_.IsEmpty();
    }

    usize Count() const noexcept {
        return terms_.Size();
    }

    // index번째 낱말이다(소문자·공백 없음, index < Count). 다음 Parse까지 유효하다.
    StringView Term(usize index) const noexcept;

    // 낱말이 모두 text에 있는지다. 낱말이 없으면 거짓이다.
    bool Matches(const GraphFindText& text) const noexcept;

    // 보이는 글 label에서 낱말과 맞는 구간을 out에 넣는다(비우고 채운다, 강조 표시용). 영문이 아닌
    // 글자는 대소문자가 같을 때만 잡는다. 오류: 할당 실패.
    Result<void> Highlights(StringView label, Array<ui::TextByteRange>& out) const noexcept;

private:
    struct Range {
        usize start = 0;
        usize size = 0;
    };

    Result<void> AddTerm(StringView word) noexcept;

    String text_;
    Array<Range> terms_;
};

} // namespace rocks::editor
