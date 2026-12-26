#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Localization/CultureTag.h>

// 언어별 정렬 비교다(Docs/Design/Localization 5.11절 — LZ13, UE FText::CompareTo·FSortPredicate).
namespace rocks {

namespace detail::collation {
struct Language;
} // namespace detail::collation

// 두 글자의 차이를 어디까지 볼지다. 앞 수준에서 갈리면 뒤 수준은 보지 않는다.
enum class TextCompareLevel : uint8 {
    Primary,   // 글자만: a = á = A
    Secondary, // + 부호: a = A, a < á (UE CompareToCaseIgnored)
    Tertiary,  // + 대소문자와 글자 모양: a < A (UE CompareTo)
    Identical  // + NFD 코드 포인트 순. 보이는 글자가 다르면 거의 언제나 순서가 정해진다
};

// 한 언어의 정렬 순서다. 화면에 이름순으로 보이는 목록에 쓴다. 할당하지 않는 정적 표의 뷰라 값으로
// 복사하고, 어느 스레드에서 써도 된다.
//
// 언제 쓰지 않나: 식별자·경로·파일에 적는 순서·해시 입력에는 StringView::CompareBytes를 쓴다. 이
// 순서는 언어와 CLDR 판에 따라 바뀐다. 숫자를 값으로 비교하지 않는다("10" < "2" — ICU 기본값과
// 같다).
//
// 비교할 글자는 그 창의 문맥으로 푼 결과다(ResolveText). Text를 바로 받지 않는 것은 비교 한 번마다
// 두 문구를 다시 푸는 비용과 해석 실패를 정렬 안에 숨기지 않기 위해서다.
//
// 입력은 유효한 UTF-8이어야 한다. 정준 동치인 글자(é와 e + U+0301)는 같다. 짧은 글자(ASCII
// 128자, 한글 28자쯤까지)는 할당하지 않고, 길면 문구 allocator(TextAllocator)를 쓴다.
//
// 사용 예(작은 목록):
//   auto culture = CultureTag::Parse(context.Culture());
//   const TextCollator order = culture ? TextCollator::Find(culture.Value()) : TextCollator();
//   names.Sort([&](const String& left, const String& right) noexcept {
//       return order.Compare(left.View(), right.View(), TextCompareLevel::Identical) < 0;
//   });
//
// 문구나 여러 열로 정렬하는 목록은 SortByShownText(Localization/TextSort.h)가 이 일을 한다.
//
// 사용 예(큰 목록 — 줄마다 키를 한 번 만든다):
//   auto made = order.TryMakeSortKey(row.name.View(), TextCompareLevel::Identical, row.key);
//   ... TextCollator::CompareSortKeys(left.key.View(), right.key.View()) < 0 ...
class ROCKS_LOCALIZATION_API TextCollator {
public:
    // Root()와 같다.
    TextCollator() noexcept = default;

    // 언어를 가리지 않는 순서다(CLDR 루트: 공백 → 문장 부호 → 기호 → 통화 → 숫자 → 문자 체계).
    static TextCollator Root() noexcept {
        return TextCollator();
    }

    // culture의 순서다. 그 언어(부모 사슬 포함)에 자기 규칙이 없으면 Root()다: en·fr처럼 루트
    // 순서가 곧 그 언어의 순서인 언어, 빈 태그, pseudo 언어, 모르는 언어. 중국어 간체는 병음순,
    // 번체는 획순이다. 실패하지 않는다.
    static TextCollator Find(const CultureTag& culture) noexcept;

    // left가 앞이면 음수, 같으면 0, 뒤면 양수다. 잘못된 UTF-8, 64 MiB 초과, 할당 실패는
    // Fatal이다(정렬 조건자는 실패를 돌려줄 수 없다). byte가 모두 같으면 읽지 않고 0이다. 밖에서 온
    // 글자는 먼저 StringView::ValidateUtf8로 본다.
    int Compare(StringView left, StringView right, TextCompareLevel level) const noexcept;
    // Tertiary로 비교한다.
    int Compare(StringView left, StringView right) const noexcept {
        return Compare(left, right, TextCompareLevel::Tertiary);
    }

    // byte 순으로 비교하면(CompareSortKeys) Compare(…, level)과 같은 순서가 되는 키를 out 뒤에
    // 붙인다. 크기는 라틴 글자와 한자마다 8 byte쯤, 한글 음절(한국어 순서에서는 한자도)마다 16–24
    // byte이고 Identical이면 NFD 글자가 더 붙는다. 같은 순서(operator==)와 같은 level로 만든
    // 키끼리만 견준다. 키를 저장하지 않는다(CLDR 판이 오르면 바뀐다). 오류: 잘못된 UTF-8
    // InvalidArgument, 64 MiB 초과 Overflow, 할당 실패(out은 그대로다).
    Result<void> TryMakeSortKey(StringView text, TextCompareLevel level,
                                Array<uint8>& out) const noexcept;

    // 두 키의 순서다(음수·0·양수).
    static int CompareSortKeys(Span<const uint8> left, Span<const uint8> right) noexcept;

    // 같은 순서인지다. 언어가 바뀌었을 때 목록을 다시 정렬할지 볼 때 쓴다.
    friend bool operator==(const TextCollator& left, const TextCollator& right) noexcept {
        return left.language_ == right.language_;
    }

private:
    explicit TextCollator(const detail::collation::Language* language) noexcept
        : language_(language) {
    }

    // 정적 표의 줄이다. null이면 루트다.
    const detail::collation::Language* language_ = nullptr;
};

} // namespace rocks
