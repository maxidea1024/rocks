#pragma once

#include <Base/Types.h>

// sky 재질이 읽는 하늘 자료다(Docs/Design/Ignis 14.14.5·14.14.6절). 추출은 읽는 것만 만들고, 읽는
// 광원만 지문에 넣는다.
namespace rocks::bake_material {

struct BakeSkyReads {
    // 주 directional이나 대기 광원의 방향·조도다.
    bool lights = false;
    // sky view LUT다.
    bool viewLuminance = false;
    // cube 면마다의 공중 원근 볼륨이다.
    bool aerialPerspective = false;

    BakeSkyReads& operator|=(const BakeSkyReads& other) noexcept {
        lights = lights || other.lights;
        viewLuminance = viewLuminance || other.viewLuminance;
        aerialPerspective = aerialPerspective || other.aerialPerspective;
        return *this;
    }
};

} // namespace rocks::bake_material
