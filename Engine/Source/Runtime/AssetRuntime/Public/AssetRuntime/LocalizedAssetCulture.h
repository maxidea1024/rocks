#pragma once

#include <Core/Text/StringView.h>

// 언어별 에셋 판의 언어 이름 규칙이다(Docs/Design/Localization 6.5절 "LZ5d1 구현 규칙"·"LZ5d2a 구현
// 규칙"). 판 경로의 언어 폴더(에디터·text-check — AssetDatabase LocalizedAssetPath.h)와 쿠킹
// 매니페스트 짝 테이블의 언어(CookedManifest — v9)가 같은 판정을 쓴다.
//
// 사용 예:
//   if (CheckLocalizedAssetCulture(parts.culture) != LocalizedCultureFolder::Valid) {
//       // 판 경로 오류 — 진단에 LocalizedCultureFolderName(…)
//   }
namespace rocks {

// 판의 언어 이름을 검사한 결과다.
enum class LocalizedCultureFolder : uint8 {
    // 정규화한 번역 언어 태그다.
    Valid,
    // 언어 태그로 읽히지만 정규화 표기와 다르다(`ko_kr`·`KO` — 정규화 표기를 알려 준다).
    NotNormalized,
    // 언어 태그 문법 밖이다(확장형이 태그 길이 상한을 넘는 긴 태그도 — 언어 폴더로 쓸 수 없다).
    NotCulture,
    // 원문 언어(`en`)다 — 원본이 그 언어의 판이다.
    SourceCulture,
    // pseudo 언어(`en-XA`·`pseudo`)다 — pseudo 글은 만들어 쓰므로 판이 없다.
    Pseudo,
    // 언어 표에 없는 언어다(언어 사슬로 고를 수 없다).
    UnknownLanguage
};

// 언어 이름 folder(판 경로의 언어 폴더나 짝 테이블의 culture — 철자 그대로)를 검사한다. 판정은
// 정규화한 태그로 Pseudo → SourceCulture → UnknownLanguage 순으로 먼저 하고, NotNormalized는
// 고치면 Valid가 될 이름에만 낸다. 할당하지 않고 전역 상태가 없다.
// 예: "ko-KR" → Valid, "ko_kr" → NotNormalized(정규화 표기 "ko-KR"), "EN" → SourceCulture,
// "en_xa" → Pseudo, "qaa" → UnknownLanguage, "Korean1" → NotCulture.
ROCKS_ASSETRUNTIME_API LocalizedCultureFolder
CheckLocalizedAssetCulture(StringView folder) noexcept;

// 검사 결과 이름이다(예 NotNormalized → "NotNormalized" — 진단·로그용, 정적 수명). 모르는 값은
// "Unknown"이다.
ROCKS_ASSETRUNTIME_API const char*
LocalizedCultureFolderName(LocalizedCultureFolder value) noexcept;

} // namespace rocks
