#pragma once

#include <Base/Types.h>

namespace sandbox::screen {

// 한 프레임이 지형을 그림자에 그린 수다(Docs/Design/Terrain 14.7.4절 — 시험·진단). 그림자를
// 캐시에서 복사한 프레임은 cache와 atlas가 모두 0이다.
struct ScreenTerrainShadowDraws {
    // 그림자 캐시에 새로 그린 수와 atlas에 바로 그린 수다.
    rocks::uint32 cache = 0;
    rocks::uint32 atlas = 0;
    // 첫 프레임부터 이 프레임까지 캐시에 그린 수의 합이다.
    rocks::uint64 cacheTotal = 0;
};

} // namespace sandbox::screen
