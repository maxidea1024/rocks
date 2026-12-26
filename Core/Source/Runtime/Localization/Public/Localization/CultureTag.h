#pragma once

#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <Core/Text/StringView.h>
#include <Localization/TextContext.h>

// 언어 태그다(Docs/Design/Localization 8.2절 — LZ3b): BCP 47 정규화와 CLDR 별칭, likely subtags로
// 채운 확장형·비교형, 부모 사슬, 언어 폴더 고르기. 표는 CLDR에서 생성했다(5.5절). 모든 함수는
// 할당하지 않고 전역 상태가 없어 어느 스레드에서 불러도 된다.
namespace rocks {

namespace detail {
struct CultureTagBuilder;
} // namespace detail

// 정규화한 태그의 최대 byte 수다(BCP 47 권장 최소 지원 길이 35보다 넉넉하다).
inline constexpr usize MaxCultureTagBytes = 64;

// 부모 사슬(BuildCultureChain)의 최대 단계 수다. 변이형을 떼는 단계와 parentLocales를 따라가는
// 단계를 합친 수다(예 hi-Latn-IN은 다섯 단계).
inline constexpr usize MaxCultureChainSteps = 16;

// 정규화한 언어 태그 값이다: language[-Script][-Region][-variant...]. 언어는 소문자, 문자 체계는
// 첫 글자만 대문자, 지역은 대문자, 변이형은 소문자이고 글자 순으로 정렬했다. 고정 크기 값 타입이라
// 할당하지 않고 복사가 싸다. 기본 생성은 빈 태그다(IsEmpty — 이 파일의 함수는 InvalidArgument로
// 거부한다).
//
// 사용 예:
//   auto tag = CultureTag::Parse("ko_kr");   // "ko-KR"
//   if (tag) { Log(tag.Value().View()); }
class ROCKS_LOCALIZATION_API CultureTag {
public:
    CultureTag() noexcept = default;

    // 태그를 읽어 정규화한다: `_`는 `-`, 대소문자 맞춤, 변이형 정렬, CLDR 별칭 적용. 받는 문법은
    // language(2–3·5–8 글자)·script(4 글자)·region(2 글자·3 숫자)·variant(5–8 영숫자 또는 숫자로
    // 시작하는 4자)이고, 별칭 표에 있는 그 밖의 옛 꼴(zh-yue·zh-min-nan·i-klingon)도 받는다.
    // 별칭(UTS #35 부록 C): iw → he, sh → sr-Latn(대체의 문자 체계·지역은 입력에 없을 때만),
    // zh-hakka → hak, zh-cmn-Hans-CN → zh-Hans-CN, 840 → US, YU → 언어에 맞는 지역(sr → RS),
    // Qaai → Zinh, polytoni → polyton. 오류: 빈 값·문법 밖(확장 -u-·사용 범위 -x-·사용 범위로만
    // 옮겨지는 zh-min·i-default·순서 어긋남·같은 변이형 두 번·ASCII 영숫자 밖) InvalidArgument,
    // 입력이나 정규화 결과가 MaxCultureTagBytes보다 김 CapacityExceeded.
    static Result<CultureTag> Parse(StringView text) noexcept;

    bool IsEmpty() const noexcept {
        return length_ == 0;
    }

    // 정규화한 표기 전체다. 반환 뷰는 이 값이 살아 있고 바뀌지 않는 동안 유효하다.
    StringView View() const noexcept;
    StringView Language() const noexcept;
    // 없으면 빈 뷰다.
    StringView Script() const noexcept;
    // 없으면 빈 뷰다.
    StringView Region() const noexcept;
    // 변이형을 `-`로 이은 것이다(앞의 `-` 없음). 없으면 빈 뷰다.
    StringView Variants() const noexcept;
    // subtag 수다(언어 1 + 문자 체계 + 지역 + 변이형). 빈 태그는 0이다.
    usize SubtagCount() const noexcept;

    friend bool operator==(const CultureTag& left, const CultureTag& right) noexcept {
        return left.View() == right.View();
    }

private:
    friend struct detail::CultureTagBuilder;

    char bytes_[MaxCultureTagBytes] = {};
    uint8 length_ = 0;
    uint8 languageLength_ = 0;
    uint8 scriptLength_ = 0;
    uint8 regionLength_ = 0;
    uint8 variantCount_ = 0;
};

// pseudo 언어(Docs/Design/Localization 8.5절 — 번역 경로 확인용, 출시 빌드에는 없다)의 태그면
// 참이다: 정규화 표기가 pseudo 또는 en-XA(표준 pseudo 태그)다. pseudo는 CLDR 표에 없으므로 확장형·
// 사슬·폴더 고르기 전에 이것으로 가른다. 예: Parse("en_xa") → 참, Parse("en-US") → 거짓.
ROCKS_LOCALIZATION_API bool IsPseudoCulture(const CultureTag& tag) noexcept;

// 오른쪽에서 왼쪽으로 쓰는 언어면 참이다(UE FCulture::IsRightToLeft): 태그의 문자 체계(없으면 CLDR
// likely subtags의 문자 체계)가 오른쪽부터 쓰는 것이다. 빈 태그·pseudo 언어·표에 없고 문자 체계도
// 적지 않은 언어는 거짓이다. 화면을 좌우로 뒤집을지 정할 때 쓴다(UI는 Application이 알아서 알린다 —
// Docs/Design/Localization 9.4a절). 예: ar·he·fa·ur → 참, az → 거짓, az-Arab·az-IR → 참.
ROCKS_LOCALIZATION_API bool IsRightToLeftCulture(const CultureTag& tag) noexcept;

// 확장형이다: CLDR likely subtags로 language-Script-Region을 다 채운다(CLDR 49판 UTS #35 Add
// Likely Subtags — Zzzz·ZZ는 없는 것으로 보고, und가 아닌 언어에 문자 체계·지역이 다 있으면 그대로,
// 아니면 언어-문자-지역, 언어-문자, 언어-지역, 언어 순으로 찾아 빈 칸만 채운다. 변이형은 그대로).
// 예: ko → ko-Kore-KR, zh-TW → zh-Hant-TW, und-TW → zh-Hant-TW, en-Zzzz → en-Latn-US.
// 오류: 빈 태그 InvalidArgument, 표에서 찾지 못함 Unsupported, 채운 결과가 MaxCultureTagBytes보다
// 김 CapacityExceeded.
ROCKS_LOCALIZATION_API Result<CultureTag> ExpandCultureTag(const CultureTag& tag) noexcept;

// 비교형이다: 확장형에서 문자 체계(언어가 und면 언어도)만 가져오고 지역은 적은 대로 둔다(ZZ는
// 없는 것으로 본다). 언어 폴더를 이 꼴로 사슬 단계와 맞춘다. 예: ko → ko-Kore, ko-KR → ko-Kore-KR,
// zh → zh-Hans.
// 오류: ExpandCultureTag와 같다.
ROCKS_LOCALIZATION_API Result<CultureTag> CultureMatchForm(const CultureTag& tag) noexcept;

// 부모 사슬이다(앞이 먼저 보는 언어). steps[0]은 요청의 확장형이고, 다음은 CLDR parentLocales의
// 비교형 또는 마지막 subtag(변이형, 그다음 지역)를 뗀 꼴이다. 원문 언어 단계는 넣지 않는다.
struct CultureChain {
    CultureTag steps[MaxCultureChainSteps];
    usize count = 0;
};

// 예: zh-TW → zh-Hant-TW, zh-Hant(parent und — zh-Hans로 가지 않는다). pt-AO → pt-Latn-AO,
// pt-Latn-PT, pt-Latn. 오류: ExpandCultureTag의 오류, 단계가 MaxCultureChainSteps보다 많음
// CapacityExceeded.
ROCKS_LOCALIZATION_API Result<CultureChain> BuildCultureChain(const CultureTag& requested) noexcept;

// 고른 언어 폴더의 색인이다(folders 인자 기준, 사슬 순서).
struct CultureFolderOrder {
    usize folders[MaxTextCultureChain];
    usize count = 0;
};

// 요청에 쓸 언어 폴더를 사슬 순서로 고른다. 폴더 태그마다 비교형을 구해 사슬 단계와 같은 것을
// 단계 순서로 넣는다. 한 단계에 여럿이면 subtag가 많은 폴더 먼저, 같으면 정규화 표기의 byte 순이다.
// 맞는 폴더가 없으면 count 0이다(원문 언어). 예: 폴더 {ko, ko-KR}, 요청 ko-KR → {1, 0}.
// folders는 이 호출 동안만 빌린다.
// 오류: 빈 요청·빈 폴더 InvalidArgument, 정규화 표기가 같은 폴더 둘 AlreadyExists, 요청이나 폴더가
// 표에 없는 언어 Unsupported, 고른 폴더가 MaxTextCultureChain보다 많음 CapacityExceeded(긴 폴더
// 태그를 확장해 MaxCultureTagBytes를 넘어도 CapacityExceeded), 사슬 오류.
ROCKS_LOCALIZATION_API Result<CultureFolderOrder>
SelectCultureFolders(const CultureTag& requested, Span<const CultureTag> folders) noexcept;

} // namespace rocks
