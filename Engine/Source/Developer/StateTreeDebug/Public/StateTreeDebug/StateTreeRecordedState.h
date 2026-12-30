#pragma once

#include <Base/Types.h>
#include <StateTree/StateTreeTypes.h>

namespace rocks {

// 기록된 활성 경로의 상태 하나다.
struct StateTreeRecordedState {
    // StateTreeRecordedAsset::number다. 부른 에셋 안의 상태면 그 에셋이다.
    uint32 asset = 0;
    StateTreeStateHandle state;

    friend constexpr bool operator==(const StateTreeRecordedState&,
                                     const StateTreeRecordedState&) noexcept = default;
};

} // namespace rocks
