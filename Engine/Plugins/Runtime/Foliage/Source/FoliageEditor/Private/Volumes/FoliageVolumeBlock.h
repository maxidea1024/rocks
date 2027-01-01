#pragma once

#include <Base/Types.h>

namespace rocks {

// 볼륨을 다시 뿌리거나 지울 수 없는 까닭이다(FoliageVolumeSession). 글은 FoliageVolumeBlockText다.
enum class FoliageVolumeBlock : uint8 {
    // 할 수 있다.
    None,
    // 고른 것에 FoliageVolume이 없다.
    NoVolume,
    // 레벨이 읽기 전용이거나 Tryout 중이다.
    LevelLocked,
    // 이미 뿌리는 중이다.
    Running,
    // 끌기처럼 아직 끝나지 않은 편집이 있다.
    EditOpen,
    // 볼륨에 spawner가 없다.
    NoSpawner,
    // spawner에 식생 타입이 없다.
    NoTypes,
    // 볼륨에 안쪽이 없다.
    NoSpace,
    // 볼륨이 심은 식생이 없다.
    NoPlants
};

} // namespace rocks
