#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks::editor {

// Audio Inspector의 사용자 설정이다(Docs/Design/AudioSystem 3.61.5절). Editor Preferences의 Audio
// Inspector 절에 서고, 바꾼 값은 사용자 층(`<UserData>/<Project>/Config/Editor.json`)에 저장된다.
// EditorAudio 모듈이 RegisterSettings로 등록하고 AudioInspectorPreferences가 읽고 쓴다.
ROCKS_STRUCT(Settings(Branch = "Editor", Section = "AudioInspector"),
             DisplayName = "Audio Inspector",
             Help = "How the Audio Inspector shows the sounds of a running engine.")
struct AudioInspectorUserSettings {
    ROCKS_GENERATED_BODY()

    // 멈춘 재생을 테이블에 남기는 시간이다.
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Playbacks",
                   DisplayName = "Keep Ended Sounds in Milliseconds", Min = 0, Max = 60000,
                   Help = "How long the table keeps a sound after it ends.")
    uint32 keepEndedMs = 5000;

    // 크기를 dB로 보인다. 툴바의 Decibels가 바꾼다.
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Playbacks", DisplayName = "Show Decibels",
                   Help = "Shows volume and amplitude in decibels instead of linear values.")
    bool showDecibels = true;
};

} // namespace rocks::editor
