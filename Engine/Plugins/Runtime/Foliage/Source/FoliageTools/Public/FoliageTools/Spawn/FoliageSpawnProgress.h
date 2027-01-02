#pragma once

#include <Base/Types.h>

namespace rocks {

// FoliageSpawnJob이 지금 하는 일이다.
enum class FoliageSpawnStage : uint8 {
    // 에셋을 읽는다.
    Preparing,
    // 숲을 자라게 한다.
    Simulating,
    // 레벨과 메시가 다 읽히기를 기다린다.
    WaitingForGround,
    // 땅에서 자리를 찾는다.
    Placing,
    // 심을 것을 모두 정했다.
    Ready,
    // 실패했거나 취소했다.
    Stopped
};

// 사람에게 보일 진행이다.
struct FoliageSpawnProgress {
    FoliageSpawnStage stage = FoliageSpawnStage::Preparing;
    // 지금 하는 일의 수다: 자라게 하는 동안은 타일, 자리를 찾는 동안은 식물이다.
    usize done = 0;
    usize total = 0;
    // 심기로 한 식물의 수다.
    usize planted = 0;
    // 다른 볼륨이 같은 자리에 이미 심어 건너뛴 수다.
    usize twins = 0;
};

} // namespace rocks
