#pragma once

#include <Meta/Annotations.h>

namespace rocks::editor {

// SoundGraph 편집기의 사용자 설정이다(Docs/Design/AudioSystem 3.60b.5절). Editor Preferences의
// Sound Graph Editor 절에 서고, 바꾼 값은 사용자 층(`<UserData>/<Project>/Config/Editor.json`)에
// 저장된다. EditorAudio 모듈이 RegisterSettings로 등록하고 SoundGraphEditorPreferences가 읽고 쓴다.
ROCKS_STRUCT(Settings(Branch = "Editor", Section = "SoundGraphEditor"),
             DisplayName = "Sound Graph Editor",
             Help = "How the sound graph editor shows a playing graph.")
struct SoundGraphEditorUserSettings {
    ROCKS_GENERATED_BODY()

    // 재생하는 동안 연결선에 소리와 값을 보인다(UE bAnimateConnections). 툴바 Wires 메뉴가 바꾼다.
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Graph", DisplayName = "Animate Wires",
                   Help = "Shows sound levels and values on the wires while the graph plays.")
    bool animateWires = true;
};

} // namespace rocks::editor
