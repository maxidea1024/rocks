#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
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
// 공급자로 설치한다. 설정은 Editor 설정 struct RegionAndLanguageSettings의 필드다(LZ5e2 — 설정
// 화면 Region & Language 절, 콘솔 이름은 그대로).
namespace rocks::editor {

// 게임 미리보기 언어 설정의 콘솔 이름이다(RegionAndLanguageSettings::previewGameLanguage의
// ConsoleName, 기본 빈 값 = 원문).
inline constexpr StringView PreviewCultureSettingName = "internationalization.preview_culture";

// RegionAndLanguageSettings(에디터 UI 언어 editorLanguage와 게임 미리보기 언어
// previewGameLanguage)를 등록한다(EditorFrameworkModule::RegisterSettings). 콘솔 이름 영역
// internationalization은 없으면 먼저 더한다(TextCatalog가 먼저 더했으면 그대로 쓴다). 오류: 설정
// 문맥의 등록 오류.
Result<void> RegisterPreviewCultureSetting(config::ConfigContext& context) noexcept;

// context의 미리보기 게임 언어 값이다(빈 뷰면 없음). RegionAndLanguageSettings가 등록되지 않은
// 문맥이면 빈 뷰다. context의 소유 스레드에서 부른다(아니면 FindSettings 계약대로 Fatal). 반환
// 뷰는 그 문맥의 다음 Sync까지 유효하다.
StringView ReadPreviewCultureSetting(const config::ConfigContext& context) noexcept;

// preview의 언어를 setting으로 고른다(Tryout 시작 때). 빈 값이면 원문 언어다. 쓸 수 없는 값(태그
// 문법·표에 없음·폴더 없음·catalog 문제)은 Warning 뒤 원문 언어다. 고른 언어는 Info로 남긴다.
// 오류: 원문 언어도 고르지 못함(할당 실패 — 원문 언어는 catalog를 읽지 않는다. Error 로그와 그
// 오류).
//
// 사용 예:
//   if (auto chosen = ApplyPreviewCulture(preview, ReadPreviewCultureSetting(settings)); !chosen) {
//       NotifyStartFailed(chosen.Error());
//   }
Result<void> ApplyPreviewCulture(TextService& preview, StringView setting) noexcept;

// Tryout 범위에 설치할 공급자다: preview가 있으면 그것, 없으면(시험 호스트) 지금 기본 공급자
// (범위가 바꾸는 것이 없다). 결과는 TextContextProviderScope에 바로 넘긴다.
TextContextProvider* TryoutTextProvider(TextService* preview) noexcept;

// 설정 화면의 언어 후보 출처 둘이다(8.4절 LZ5e2·LZ5e5a3): 에디터 UI 번역 서비스(ui — 엔진 번역만)는
// EditorCultureOptions, 미리보기 번역 서비스(preview)는 PreviewCultureOptions에 건다. RunShell이 그
// 수명 동안 쥔다(패널보다 먼저 만들어 나중에 부서진다). null 서비스(시험 호스트)는 걸지 않는다(그
// 후보는 원문 언어 하나). 걸지 못하면 Warning 뒤 그 후보는 원문 언어 하나다. 소멸이 건 출처를
// 푼다. 셸 스레드 전용이다.
//
// 사용 예(RunShell):
//   const ShellCultureOptionSources cultureOptions(args.textService, args.previewTextService);
class ShellCultureOptionSources {
public:
    ShellCultureOptionSources(TextService* ui, TextService* preview) noexcept;
    ~ShellCultureOptionSources() noexcept;

    ShellCultureOptionSources(const ShellCultureOptionSources&) = delete;
    ShellCultureOptionSources& operator=(const ShellCultureOptionSources&) = delete;

    // 에디터 UI 언어 출처를 걸었는지다.
    bool EditorAttached() const noexcept {
        return editorAttached_;
    }

    // 미리보기 게임 언어 출처를 걸었는지다.
    bool PreviewAttached() const noexcept {
        return previewAttached_;
    }

private:
    bool editorAttached_ = false;
    bool previewAttached_ = false;
};

// 후보 출처의 list 함수다(state는 TextService — LocalizedCultures를 태그 글자로 out에 쓴다).
// 실패는 Warning 뒤 그 오류다(out은 비어 있다). 시험이 직접 부른다.
Result<void> ListLocalizedCultures(void* state, Array<String>& out) noexcept;

} // namespace rocks::editor
