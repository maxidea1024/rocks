#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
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

    explicit AudioInspectorUserSettings(Allocator& allocator) noexcept
        : hiddenColumns(allocator), shownColumns(allocator) {
    }

    // 멈춘 재생을 테이블에 남기는 시간이다.
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Playbacks",
                   DisplayName = "Keep Ended Sounds in Milliseconds", Min = 0, Max = 60000,
                   Help = "How long the table keeps a sound after it ends.")
    uint32 keepEndedMs = 5000;

    // 크기를 dB로 보인다. 툴바의 Decibels가 바꾼다.
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Playbacks", DisplayName = "Show Decibels",
                   Help = "Shows volume and amplitude in decibels instead of linear values.")
    bool showDecibels = true;

    // 처음에 보이지만 사용자가 숨긴 열이다("<테이블>.<열>" — 예: "Playbacks.Pitch"). 헤더의 메뉴가
    // 바꾼다. 모르는 이름은 그대로 둔다. 설정 화면에는 나오지 않는다.
    ROCKS_PROPERTY(UserConfig) Array<String> hiddenColumns;

    // 처음에 숨지만 사용자가 보이게 한 열이다(예: "Playbacks.LowPass"). 나머지는 hiddenColumns와
    // 같다.
    ROCKS_PROPERTY(UserConfig) Array<String> shownColumns;
};

} // namespace rocks::editor
