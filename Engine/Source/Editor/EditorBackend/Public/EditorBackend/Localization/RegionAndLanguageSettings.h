#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>

namespace rocks::editor {

// 지역·언어 설정이다(Docs/Design/Localization 8.4절 "LZ5e 구현 규칙" — UE
// UInternationalizationSettingsModel, Editor Preferences의 Region & Language 절). Editor branch
// 설정 struct라 설정 화면에 서고 바꾼 값은 사용자 층 Editor 파일에 저장된다(게임 언어 설정
// internationalization.culture와 따로 — UE 에디터 설정 파일과 같다). EditorFramework 모듈이
// 등록한다. 에디터 UI 언어는 호스트가 시작 때 읽고 바뀌면 바로 따른다(LZ5e5a). 미리보기 게임
// 언어는 셸이 Tryout을 시작할 때 읽는다(바꾸면 다음 Tryout부터다 — UE도 PIE 시작 때 정한다).
//
// 사용 예:
//   const void* found = context.FindSettings(GeneratedType<RegionAndLanguageSettings>::Id());
//   const StringView tag =
//       found != nullptr
//           ? static_cast<const RegionAndLanguageSettings*>(found)->previewGameLanguage.View()
//           : StringView();  // 빈 값 = 원문 언어
ROCKS_STRUCT(Settings(Branch = "Editor", Section = "RegionAndLanguage"),
             DisplayName = "Region & Language",
             Help = "The languages the editor uses for its interface and for game previews.")
struct RegionAndLanguageSettings {
    ROCKS_GENERATED_BODY()

    explicit RegionAndLanguageSettings(Allocator& allocator) noexcept
        : editorLanguage(allocator), editorFormatCulture(allocator),
          previewGameLanguage(allocator) {
    }

    // 에디터 UI 언어 태그다(빈 값이면 OS UI 언어 → 원문 언어 — UE Editor Language). 후보는 엔진
    // 번역이 있는 언어다(EditorCultureOptions). 명령줄 --culture=가 이긴다. 콘솔 이름은
    // EditorShellApi EditorCultureSettingName과 같다.
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Internationalization",
                   DisplayName = "Editor Language",
                   Help = "Culture tag the editor UI uses, such as ko or pt-BR. Empty uses the OS "
                          "UI languages and then the source language. --culture= on the command "
                          "line wins.",
                   ConsoleName = "internationalization.editor_culture",
                   Options = "rocks::editor::EditorCultureOptions::EditorLanguages")
    String editorLanguage;

    // 에디터 UI가 숫자·날짜·시각을 쓰는 지역이다(8.8절 LZ10d — UE Editor Locale). 빈 값이면 OS 지역
    // 서식이다. 번역은 바꾸지 않는다. 후보는 표기 데이터가 있는 모든 언어다. 명령줄
    // --format-culture=가 이긴다. 콘솔 이름은 EditorShellApi EditorFormatCultureSettingName과 같다.
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Internationalization",
                   DisplayName = "Editor Region Format",
                   Help = "Culture tag that formats numbers, dates, and times in the editor UI, "
                          "such as de or en-GB. Empty uses the OS region. --format-culture= on "
                          "the command line wins.",
                   ConsoleName = "internationalization.editor_format_culture",
                   Options = "rocks::editor::EditorCultureOptions::EditorFormatCultures")
    String editorFormatCulture;

    // Tryout에서 게임 글이 쓰는 언어 태그다(빈 값이면 원문 언어 — UE PreviewGameLanguage). 후보는
    // 번역이 있는 언어다(PreviewCultureOptions). 콘솔 이름은 처음 CVar 때와 같다.
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Internationalization",
                   DisplayName = "Preview Game Language",
                   Help = "Culture tag the game text uses in Tryout, such as ko or pt-BR. Empty "
                          "uses the source language.",
                   ConsoleName = "internationalization.preview_culture",
                   Options = "rocks::editor::PreviewCultureOptions::PreviewGameLanguages")
    String previewGameLanguage;
};

} // namespace rocks::editor
