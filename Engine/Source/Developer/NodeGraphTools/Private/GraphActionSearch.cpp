#include <NodeGraphTools/GraphActionSearch.h>

#include <Core/Text/StringBuilder.h>
#include <Core/Text/Unicode.h>

// 노드 메뉴 검색 점수다(Docs/Design/NodeGraph 11.4절 NG5e 세부 GD-V47).
namespace rocks::nodegraph {

namespace {

// 검색어·이름·키워드를 나누는 공백이다(UE ParseIntoArray(" ") — 탭·줄바꿈도 나눈다).
bool GraphActionIsSearchSpace(char character) noexcept {
    return character == ' ' || character == '\t' || character == '\n' || character == '\r';
}

// 분류 경로 구분자다("Math|Arithmetic").
constexpr char GraphActionSearchCategorySeparator = '|';

// 목록 가중(UE CollectSearchTextWeightInfo 순서 — 키워드, 메뉴 설명, 노드 제목, 분류)이다. Rocks
// 항목은 메뉴 설명과 노드 제목이 같은 이름이다.
struct SearchListWeight {
    GraphActionSearchList list;
    int64 weight;
};

constexpr SearchListWeight SearchListWeights[] = {
    {GraphActionSearchList::Keywords, GraphActionKeywordWeight},
    {GraphActionSearchList::Title, GraphActionDescriptionWeight},
    {GraphActionSearchList::Title, GraphActionTitleWeight},
    {GraphActionSearchList::Category, GraphActionCategoryWeight},
};

// source를 나눈 단어마다 visit(word)를 부른다(빈 단어는 건너뛴다).
template <class Visit>
Result<void> ForEachSearchWord(StringView source, bool splitCategory, Visit&& visit) noexcept {
    const char* data = source.Data();
    const usize size = source.ByteCount();
    usize start = 0;
    for (usize index = 0; index <= size; ++index) {
        const bool end = index == size || GraphActionIsSearchSpace(data[index]) ||
                         (splitCategory && data[index] == GraphActionSearchCategorySeparator);
        if (!end) {
            continue;
        }

        if (index > start) {
            if (auto visited = visit(StringView(data + start, index - start)); !visited) {
                return visited;
            }
        }

        start = index + 1;
    }

    return Result<void>::Success();
}

} // namespace

Result<void> GraphActionTerms::Parse(StringView filter) noexcept {
    text_.Clear();
    terms_.Clear();
    StringBuilder<> folded(text_.GetAllocator());
    auto parsed = ForEachSearchWord(filter, false, [this, &folded](StringView word) noexcept {
        folded.Clear();
        if (auto fold = TrySimpleCaseFold(word, folded); !fold) {
            return fold;
        }

        const Range range{text_.View().ByteCount(), folded.ByteCount()};
        if (auto appended = text_.TryAppend(folded.View()); !appended) {
            return appended;
        }

        return terms_.TryPushBack(range);
    });
    if (!parsed) {
        text_.Clear();
        terms_.Clear();
    }

    return parsed;
}

StringView GraphActionTerms::Term(usize index) const noexcept {
    const Range& range = terms_[index];
    return StringView(text_.View().Data() + range.start, range.size);
}

Result<void> GraphActionSearchText::AddWords(GraphActionSearchList list, StringView source,
                                             bool splitCategory) noexcept {
    StringBuilder<> folded(text_.GetAllocator());
    Array<Range>& words = words_[static_cast<uint32>(list)];
    return ForEachSearchWord(source, splitCategory,
                             [this, &folded, &words](StringView word) noexcept {
                                 folded.Clear();
                                 if (auto fold = TrySimpleCaseFold(word, folded); !fold) {
                                     return fold;
                                 }

                                 const Range range{text_.View().ByteCount(), folded.ByteCount()};
                                 if (auto appended = text_.TryAppend(folded.View()); !appended) {
                                     return appended;
                                 }

                                 return words.TryPushBack(range);
                             });
}

Result<void> GraphActionSearchText::Build(const GraphActionEntry& entry) noexcept {
    text_.Clear();
    for (Array<Range>& words : words_) {
        words.Clear();
    }

    const StringView sources[GraphActionSearchListCount] = {entry.displayName, entry.keywords,
                                                            entry.category};
    Result<void> built = Result<void>::Success();
    for (uint32 list = 0; built && list < GraphActionSearchListCount; ++list) {
        if (list > 0) {
            built = text_.TryAppend("\n");
        }

        if (built) {
            const auto kind = static_cast<GraphActionSearchList>(list);
            built = AddWords(kind, sources[list], kind == GraphActionSearchList::Category);
        }
    }

    if (!built) {
        text_.Clear();
        for (Array<Range>& words : words_) {
            words.Clear();
        }
    }

    return built;
}

StringView GraphActionSearchText::Word(GraphActionSearchList list, usize index) const noexcept {
    const Range& range = words_[static_cast<uint32>(list)][index];
    return StringView(text_.View().Data() + range.start, range.size);
}

Optional<int64> ScoreGraphAction(const GraphActionSearchText& text,
                                 const GraphActionTerms& terms) noexcept {
    const StringView full = text.Text();
    for (usize index = 0; index < terms.Count(); ++index) {
        if (!full.Contains(terms.Term(index), StringComparison::CaseSensitive)) {
            return {};
        }
    }

    int64 total = 0;
    for (usize index = 0; index < terms.Count(); ++index) {
        const StringView term = terms.Term(index);
        // 위에서 모든 검색어가 검색 글에 있음을 확인했다.
        total += GraphActionSearchTextBonus;
        for (const SearchListWeight& weighted : SearchListWeights) {
            const usize count = text.WordCount(weighted.list);
            int64 perList = 0;
            int64 wholeMatches = 0;
            for (usize word = 0; word < count; ++word) {
                const StringView candidate = text.Word(weighted.list, word);
                if (candidate.StartsWith(term, StringComparison::CaseSensitive)) {
                    perList += word == 0 ? weighted.weight * GraphActionWholeMatchMultiplier
                                         : weighted.weight;
                    ++wholeMatches;
                } else if (candidate.Contains(term, StringComparison::CaseSensitive)) {
                    perList += weighted.weight;
                }
            }

            // 단어 가운데 온전 일치가 많을수록 키운다(UE PercentAdjust — 정수 나눗셈 그대로).
            if (wholeMatches != 0) {
                perList *= (GraphActionPercentBase / static_cast<int64>(count)) * wholeMatches;
            }

            total += perList;
        }
    }

    return total;
}

} // namespace rocks::nodegraph
