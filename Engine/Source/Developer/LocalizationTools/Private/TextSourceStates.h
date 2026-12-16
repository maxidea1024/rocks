#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Localization/TextKey.h>
#include <TextCatalog/CatalogInspection.h>

// 원문 하나의 번역 상태다(Docs/Design/Localization 7.7절 "LZ3i 구현 규칙" — text-status 분류,
// "LZ3j 구현 규칙" — 내보내기 상태). text-status가 세고(needs-review는 translated 열에 센다)
// text-export가 고른다. 모듈 안에서만 쓴다.
namespace rocks {

// 이름 순서가 아니라 값 순서가 이름 표(TextSourceStateName)의 차례다.
enum class TextSourceState : uint8 {
    Translated,  // 확정했고 지금 원문 위(state가 reviewed·needs-review가 아님)
    Reviewed,    // 확정했고 state: reviewed
    NeedsReview, // 확정했지만 text-sync가 확인을 요청함(state: needs-review)
    Stale,       // 확정했지만 원문이 바뀜
    Unaccepted,  // 손으로 고치고 확정 전
    New,         // 번역 없음
    Rejected     // 필드 검사 거부·언어 파일 둘·항목 검사 오류
};

inline constexpr usize TextSourceStateCount = 7;

// 메타데이터 원문 영역 이름의 머리다(`Meta.<모듈>` — 모듈은 그 원문을 처음 정의한 Meta 파일
// 이름이다, 7.7절 "LZ5a2c1 구현 규칙"). text-status 영역과 text-export CSV `area` 열이 쓴다.
inline constexpr StringView TextMetadataAreaPrefix = "Meta.";

// 에셋 원문 영역 이름의 머리다(`Assets.<폴더>` — 폴더는 그 원문을 처음 정의한 Assets 파일 이름이다,
// 7.7절 "LZ5c3b2 구현 규칙"). 이름 구성 요소·`_Root`에는 `,`·`"`·공백이 없어 따옴표 없이 쓴다.
inline constexpr StringView TextAssetsAreaPrefix = "Assets.";

// 범위의 파일 영역 머리다(메타데이터 `Meta.`, 에셋 `Assets.` — 코드 문구는 키의 첫 segment가
// 영역이라 머리가 없어 빈 값이다).
inline StringView TextAreaPrefixOf(TextCatalogScope scope) noexcept {
    if (scope == TextCatalogScope::Metadata) {
        return TextMetadataAreaPrefix;
    }

    return scope == TextCatalogScope::Assets ? TextAssetsAreaPrefix : StringView();
}

// 상태 이름(`translated`·`reviewed`·`needs-review`·`stale`·`unaccepted`·`new`·`rejected`)이다.
// 열거 밖 값은 계약 위반(Fatal)이다.
StringView TextSourceStateName(TextSourceState state) noexcept;

// 이름을 상태로 되돌린다(대소문자 구분). 모르는 이름이면 거짓이다.
bool TryParseTextSourceState(StringView name, TextSourceState& out) noexcept;

// 원문마다(inspection.sources 순) 상태를 고르고(위에서부터 처음 맞는 것: rejected → new →
// unaccepted → stale → reviewed → needs-review → translated), 번역문을 보일 항목(entries 색인 —
// 번역문이 있는 첫 항목, 없으면 IndexNone)을 채운다. 원문을 찾지 못한 항목의 상태
// (UnknownKey·SourceRejected)가 원문 색인을 가지면 계약 위반(Fatal)이다. 오류: 할당 실패.
Result<void> ClassifyTextSources(const TextCatalogInspection& inspection,
                                 Array<TextSourceState>& states,
                                 Array<usize>& textEntries) noexcept;

} // namespace rocks
