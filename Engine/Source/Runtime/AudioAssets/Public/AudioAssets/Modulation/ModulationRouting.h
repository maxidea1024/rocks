#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

// 대상 routing이다(Docs/Design/AudioSystem 3.53.4절, UE EModulationRouting — SoundModulation
// Destination.h). 재생·사운드 층이 아래 층(사운드·분류)의 대상 설정을 어떻게 쓰는지 정한다.
namespace rocks {

ROCKS_ENUM()
enum class ModulationRouting : uint8 {
    // 아래 층 설정을 그대로 쓴다(기본).
    Inherit = 0,
    // 모듈레이터 없음, 기본값은 매개변수 기본.
    Disable = 1,
    // 이 층 설정만 쓴다.
    Override = 2,
    // 이 층과 아래 층 모듈레이터의 합집합, 기본값은 이 층 값.
    Union = 3
};

} // namespace rocks
