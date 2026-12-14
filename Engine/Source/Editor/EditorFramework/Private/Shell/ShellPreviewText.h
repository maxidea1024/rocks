#pragma once

#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks {

class TextContextProvider;
class TextService;

namespace config {

class ConfigContext;

} // namespace config

} // namespace rocks

// 에디터의 게임 미리보기 언어다(Docs/Design/Localization 8.4절 "구현(LZ3f3)", UE
// EnableGameLocalizationPreview). 호스트가 만든 게임용
// TextService(HostTextServiceRole::GamePreview)의 언어를 Tryout 시작 때 설정
// internationalization.preview_culture로 고르고, Tryout 세션 시작·프레임 동안 그 서비스를 기본
// 공급자로 설치한다.
namespace rocks::editor {

// 게임 미리보기 언어 설정 이름이다(사용자 설정 CVar, 기본 빈 값 = 원문).
inline constexpr StringView PreviewCultureSettingName = "internationalization.preview_culture";

// internationalization.preview_culture를 등록한다(EditorFrameworkModule::RegisterSettings). 콘솔
// 이름 영역 internationalization은 없으면 더한다(TextCatalog가 먼저 더했으면 그대로 쓴다). 오류:
// 설정 문맥의 등록 오류.
Result<void> RegisterPreviewCultureSetting(config::ConfigContext& context) noexcept;

// internationalization.preview_culture의 값이다(빈 뷰면 없음 — 이 스레드에 묶인 설정 snapshot의
// 값). 등록 뒤 게임 스레드에서 부른다(묶인 설정이 없으면 CVar 계약대로 Fatal). 반환 뷰는 다음
// 설정 Sync까지 유효하다.
StringView ReadPreviewCultureSetting() noexcept;

// preview의 언어를 setting으로 고른다(Tryout 시작 때). 빈 값이면 원문 언어다. 쓸 수 없는 값(태그
// 문법·표에 없음·폴더 없음·catalog 문제)은 Warning 뒤 원문 언어다. 고른 언어는 Info로 남긴다.
// 오류: 원문 언어도 고르지 못함(할당 실패 — 원문 언어는 catalog를 읽지 않는다. Error 로그와 그
// 오류).
//
// 사용 예:
//   if (auto chosen = ApplyPreviewCulture(preview, ReadPreviewCultureSetting()); !chosen) {
//       NotifyStartFailed(chosen.Error());
//   }
Result<void> ApplyPreviewCulture(TextService& preview, StringView setting) noexcept;

// Tryout 범위에 설치할 공급자다: preview가 있으면 그것, 없으면(시험 호스트) 지금 기본 공급자
// (범위가 바꾸는 것이 없다). 결과는 TextContextProviderScope에 바로 넘긴다.
TextContextProvider* TryoutTextProvider(TextService* preview) noexcept;

} // namespace rocks::editor
