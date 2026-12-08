#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// Wave 진동자의 처음 위상이다(UE EInitialWaveOscillatorOffsetType — 37.8.2절). Random은 [0, 2π)
// 난수, Zero는 0(sin 0에서 시작)이다.
ROCKS_ENUM()
enum class WaveOscillatorOffset : uint8 {
    Random,
    Zero
};

} // namespace rocks
