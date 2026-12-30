#pragma once

#include <Core/Containers/Array.h>
#include <EngineAudio/ControlMixProfile.h>
#include <Meta/Annotations.h>

namespace rocks {

// 저장한 컨트롤 믹스 프로필 전부다(Docs/Design/AudioSystem 3.65.3절). 사용자 층의 값이라 음량 같은
// 다른 사용자 설정과 같은 파일(`<UserData>/<Project>/Config/Engine.json`)에 저장된다. 게임이 쓰는
// 저장소라 설정 화면에는 나오지 않는다(Edit 아님). 읽고 쓰는 일은 ControlMixProfiles.h의 함수나
// AudioEngineSubsystem이 한다.
ROCKS_STRUCT(Settings(Branch = "Engine", Section = "AudioControlMixProfiles"),
             DisplayName = "Audio Control Mix Profiles",
             Help = "Control mix values saved by the player.")
struct ControlMixProfileSettings {
    ROCKS_GENERATED_BODY()

    explicit ControlMixProfileSettings(Allocator& allocator) noexcept : profiles(allocator) {
    }

    // (mix, index)마다 하나다. 손으로 고친 파일에 둘이면 앞의 것을 쓴다.
    ROCKS_PROPERTY(UserConfig) Array<ControlMixProfile> profiles;
};

} // namespace rocks
