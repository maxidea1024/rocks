#pragma once

#include <Base/Types.h>

namespace sandbox::screen {

// 한 프레임의 장면 view에 보인 지형 component를 어느 길로 그렸는지다(Docs/Design/Terrain 16.11절 —
// 시험·진단). 반사 capture의 view는 세지 않는다.
struct ScreenTerrainRows {
    // heightmap으로 그린 수와 Polyte 메시가 대신 그린 수다.
    rocks::uint32 heightmap = 0;
    rocks::uint32 polyte = 0;
    // 머티리얼을 기다려 엔진 기본으로 그렸거나 빠진 지형과 편집 표시의 수다.
    rocks::uint32 waiting = 0;
};

} // namespace sandbox::screen
