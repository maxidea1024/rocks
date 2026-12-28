#pragma once

#include <Base/Types.h>

namespace rocks {

// 남은 grass map을 끝까지 만든 결과다(TerrainGrassBuilder::Finish,
// TerrainEditorWorldService::BuildGrassMaps — Docs/Design/Terrain 6.8.2절). 수는 component 수다.
struct TerrainGrassBuildSummary {
    // 새 grass map을 넣은 수다.
    uint32 built = 0;
    // 낡은 map이 남은 수다: 취소했거나, 숨겨 그릴 수 없거나, 렌더러가 준비되지 않았다.
    uint32 outdated = 0;
    // 머티리얼을 저장하지 않았거나 읽지 못해 견주지 못한 수다.
    uint32 waiting = 0;
    // 그리지 못해 Error를 남긴 수다.
    uint32 failed = 0;
    // 다시 만들게 했지만 만들지 못한 수다. 저장된 map은 지금 입력의 것이라 낡지 않았다.
    uint32 notRebuilt = 0;
    // 레벨에 아직 저장하지 않은 새 map의 수다. BuildGrassMaps만 채운다.
    uint32 unsaved = 0;
    // 사용자가 취소했다.
    bool isCancelled = false;
    // component를 훑지 못해(할당 실패) 위의 수를 믿을 수 없다.
    bool isUnknown = false;

    // 만들어야 할 map을 모두 만들었는지다.
    bool IsComplete() const noexcept {
        return outdated == 0 && waiting == 0 && failed == 0 && notRebuilt == 0 && !isUnknown;
    }
};

} // namespace rocks
