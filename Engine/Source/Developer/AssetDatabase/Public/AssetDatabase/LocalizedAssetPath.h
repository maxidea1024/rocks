#pragma once

#include <AssetDatabase/LogicalPath.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

// 언어별 에셋 판의 경로 규칙이다(Docs/Design/Localization 6.5절 "LZ5d1 구현 규칙"). 논리 경로
// `/<마운트>/Localized/<언어>/<나머지>`가 판이고 그 원본은 `/<마운트>/<나머지>`다. 판은 제
// AssetId를 가진 따로인 에셋이고, 에디터·쿠커·text-check가 이 규칙으로 원본과 짝짓는다(UE
// `L10N/<culture>` 폴더 — PackageLocalizationCache).
//
// 사용 예:
//   const LocalizedAssetPathParts parts = SplitLocalizedAssetPath(path);
//   if (parts.kind == LocalizedAssetPathKind::Variant &&
//       CheckLocalizedAssetCulture(parts.culture) == LocalizedCultureFolder::Valid) {
//       auto source = LocalizedAssetSourcePath(allocator, path);   // "/Game/Audio/Intro"
//   }
namespace rocks {

// 판 폴더 이름(마운트 바로 아래)의 비교 키다. 폴더 이름은 논리 경로처럼 대소문자를 가리지 않는다.
inline constexpr StringView LocalizedAssetFolderKey = "localized";

// 논리 경로의 판 모양이다.
enum class LocalizedAssetPathKind : uint8 {
    // 마운트 바로 아래 첫 구성 요소가 Localized가 아니다(보통 에셋 — 원본일 수 있다).
    Source,
    // `/<마운트>/Localized/<언어>/<나머지>`다(나머지는 구성 요소 하나 이상).
    Variant,
    // `/<마운트>/Localized` 자체나 `/<마운트>/Localized/<x>`다(언어 폴더 아래가 아니다).
    NoCultureFolder,
    // 나머지의 첫 구성 요소가 또 Localized다(판의 판 — `/Game/Localized/ko/Localized/ja/X`).
    Nested
};

// 판 경로를 가른 결과다. culture·relative는 가른 경로의 Text() 안 뷰이고(Variant일 때만 비지
// 않는다) 그 경로가 살아 있고 바뀌지 않는 동안 유효하다.
struct LocalizedAssetPathParts {
    LocalizedAssetPathKind kind = LocalizedAssetPathKind::Source;
    // 언어 폴더 이름(철자 그대로 — 예 "ko-KR")이다.
    StringView culture;
    // 언어 폴더 뒤 경로(예 "Audio/Intro")다.
    StringView relative;
};

// path의 판 모양을 가른다. 할당하지 않는다. 옮겨 간(빈) 경로는 Source다.
ROCKS_ASSETDATABASE_API LocalizedAssetPathParts
SplitLocalizedAssetPath(const LogicalPath& path) noexcept;

// 판 path의 원본 논리 경로(같은 마운트 + 나머지)다. 예: "/Game/Localized/ko/Audio/Intro" →
// "/Game/Audio/Intro". 오류: path가 Variant가 아님 InvalidArgument, 할당 실패.
ROCKS_ASSETDATABASE_API Result<LogicalPath>
LocalizedAssetSourcePath(Allocator& allocator, const LogicalPath& path) noexcept;

// 판의 언어 폴더 이름을 검사한 결과다.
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

// 언어 폴더 이름 folder(판 경로의 culture — 철자 그대로)를 검사한다. 판정은 정규화한 태그로
// Pseudo → SourceCulture → UnknownLanguage 순으로 먼저 하고, NotNormalized는 고치면 Valid가 될
// 폴더에만 낸다. 할당하지 않는다.
// 예: "ko-KR" → Valid, "ko_kr" → NotNormalized(정규화 표기 "ko-KR"), "EN" → SourceCulture,
// "en_xa" → Pseudo, "qaa" → UnknownLanguage, "Korean1" → NotCulture.
ROCKS_ASSETDATABASE_API LocalizedCultureFolder
CheckLocalizedAssetCulture(StringView folder) noexcept;

// 검사 결과 이름이다(예 NotNormalized → "NotNormalized" — 진단·로그용, 정적 수명). 모르는 값은
// "Unknown"이다.
ROCKS_ASSETDATABASE_API const char*
LocalizedCultureFolderName(LocalizedCultureFolder value) noexcept;

} // namespace rocks
