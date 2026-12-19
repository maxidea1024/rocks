#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>

namespace rocks::editor {

// 지역·언어 설정이다(Docs/Design/Localization 8.4절 "LZ5e 구현 규칙" — UE
// UInternationalizationSettingsModel, Editor Preferences의 Region & Language 절). Editor branch
// 설정 struct라 설정 화면에 서고 바꾼 값은 사용자 층에 저장된다. EditorFramework 모듈이 등록하고,
// 셸이 Tryout을 시작할 때 읽는다(바꾸면 다음 Tryout부터다 — UE도 PIE 시작 때 정한다).
//
// 사용 예:
//   const void* found = context.FindSettings(GeneratedType<RegionAndLanguageSettings>::Id());
//   const StringView tag =
//       found != nullptr
//           ? static_cast<const RegionAndLanguageSettings*>(found)->previewGameLanguage.View()
//           : StringView();  // 빈 값 = 원문 언어
ROCKS_STRUCT(Settings(Branch = "Editor", Section = "RegionAndLanguage"),
             DisplayName = "Region & Language",
             Help = "The languages the editor uses for previews.")
struct RegionAndLanguageSettings {
    ROCKS_GENERATED_BODY()

    explicit RegionAndLanguageSettings(Allocator& allocator) noexcept
        : previewGameLanguage(allocator) {
    }

    // Tryout에서 게임 글이 쓰는 언어 태그다(빈 값이면 원문 언어 — UE PreviewGameLanguage). 후보는
    // 번역이 있는 언어다(PreviewCultureOptions). 콘솔 이름은 처음 CVar 때와 같다.
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Internationalization",
                   DisplayName = "Preview Game Language",
                   Help = "Culture tag the game text uses in Tryout, such as ko or pt-BR. Empty "
                          "uses the source language. The editor UI language is "
                          "internationalization.culture.",
                   ConsoleName = "internationalization.preview_culture",
                   Options = "rocks::editor::PreviewCultureOptions::PreviewGameLanguages")
    String previewGameLanguage;
};

} // namespace rocks::editor
