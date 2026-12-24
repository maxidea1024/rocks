#pragma once

#include <Base/Types.h>

namespace rocks {

// TerrainGrassBuilder::Finish가 한 일이다(Docs/Design/Terrain 6.8.2절). 수는 component 수다.
struct TerrainGrassBuildSummary {
    // 새 grass map을 저장한 수다.
    uint32 built = 0;
    // 낡은 map이 남은 수다: 취소했거나, 숨겨 그릴 수 없거나, 머티리얼을 저장하지 않았거나,
    // 머티리얼을 읽지 못했다.
    uint32 outdated = 0;
    // 그리지 못해 Error를 남긴 수다.
    uint32 failed = 0;
    // 사용자가 취소했다.
    bool isCancelled = false;

    // 지금 입력으로 만든 map이 모두 있는지다.
    bool IsComplete() const noexcept {
        return outdated == 0 && failed == 0;
    }
};

} // namespace rocks
