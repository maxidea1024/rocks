#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks::editor {

// 원천 파일을 여는 편집기다(Docs/Design/ScriptRuntime/36-EI6f4.ko.md 32.122절 d1-D1 — UE
// PreferredAccessor 대응, 값은 Rocks가 지원하는 셋).
ROCKS_ENUM()
enum class SourceCodeEditor : uint8 {
    // Visual Studio Code로 열고 줄·열로 옮긴다(UE VisualStudioCodeSourceCodeAccessor).
    VisualStudioCode ROCKS_ENUMERATOR(DisplayName = "Visual Studio Code") = 0,
    // Visual Studio로 열고 줄로 옮긴다(UE VisualStudioSourceCodeAccessor — DTE, EI6f4d2).
    VisualStudio ROCKS_ENUMERATOR(DisplayName = "Visual Studio") = 1,
    // OS가 그 형식에 연결한 앱으로 연다(줄로 옮기지 않는다).
    SystemDefault ROCKS_ENUMERATOR(DisplayName = "System Default") = 2
};

// 원천 열기 설정이다(32.122절 d1-D1 — UE USourceCodeAccessSettings). Editor branch 설정 struct라
// Editor Preferences의 Source Code 절에 서고 바꾼 값은 사용자 층에 저장된다. EditorFramework 모듈이
// 등록하고, 셸의 SourceCodeAccess 서비스가 열 때마다 읽는다(설정 화면에서 바꾸면 다음 열기부터다).
//
// 사용 예:
//   SourceCodeAccessSettings settings;
//   settings.editor = SourceCodeEditor::SystemDefault;
ROCKS_STRUCT(Settings(Branch = "Editor", Section = "SourceCodeAccess"), DisplayName = "Source Code",
             Help = "How the editor opens source files.")
struct SourceCodeAccessSettings {
    ROCKS_GENERATED_BODY()

    // 원천 파일을 여는 앱이다(기본 Visual Studio Code).
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Accessor", DisplayName = "Source Code Editor",
                   Help = "The application that opens source files. Visual Studio Code and Visual "
                          "Studio move to the line; System Default opens the file only.")
    SourceCodeEditor editor = SourceCodeEditor::VisualStudioCode;
};

} // namespace rocks::editor
