#pragma once

#include <Base/Types.h>
#include <Core/Math/Color.h>
#include <Meta/Annotations.h>

namespace rocks::editor {

// 글꼴 편집기 사용자 설정이다(Docs/Design/Font 17.3절). Editor branch의 설정 struct라 Editor
// Preferences의 Font Editor 절에 서고, Font 창에서 바꾼 색도 사용자 층에 저장된다. 열려 있는 창
// 모두와 다음에 여는 창이 쓴다. 글과 배율, metric 표시는 창마다라 여기 없다. EditorFont 모듈이
// 등록한다.
//
// 사용 예:
//   const FontEditorSettings* settings = config.Find<FontEditorSettings>();
//   const LinearColor behind = LinearColor::FromSRGB(settings->backgroundColor);
ROCKS_STRUCT(Settings(Branch = "Editor", Section = "FontEditor"), DisplayName = "Font Editor",
             Help = "How the font editor displays fonts.")
struct FontEditorSettings {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, UserConfig, Category = "Preview", DisplayName = "Background Color",
                   Help = "The color behind the preview text.")
    Color backgroundColor{0, 0, 0, 255};
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Preview", DisplayName = "Foreground Color",
                   Help = "The color of the preview text.")
    Color foregroundColor{255, 255, 255, 255};
};

} // namespace rocks::editor
