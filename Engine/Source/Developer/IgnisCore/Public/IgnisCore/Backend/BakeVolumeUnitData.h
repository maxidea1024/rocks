#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <IgnisCore/Backend/BakeSampleTotals.h>
#include <IgnisCore/Backend/BakeWorkUnit.h>
#include <IgnisCore/Volume/BakeVolumeAccumulator.h>
#include <IgnisCore/Volume/BakeVolumeGrid.h>

namespace rocks::ignis {

// 볼륨 벽돌 단위 하나의 누적 값이다.
struct BakeVolumeUnitData {
    // 표본이 없는 자료를 만든다. unit은 ListBakeWorkUnits가 만든 VolumeBricks 단위다.
    //
    // 실패: OutOfMemory.
    ROCKS_IGNISCORE_API static Result<BakeVolumeUnitData> TryMake(const BakeWorkUnit& unit,
                                                                  Allocator& allocator) noexcept;

    explicit BakeVolumeUnitData(Allocator& allocator) noexcept : points(allocator) {
    }

    // 모든 표본점의 표본 수다. 반구마다 따로 센다.
    ROCKS_IGNISCORE_API BakeSampleTotals SumSamples() const noexcept;

    BakeWorkUnit unit;
    // 벽돌 × BakeVolumeBrickPoints개다. 벽돌 안 순서는 BakeVolumeBrick::SampleAt과 같다.
    Array<BakeVolumeAccumulator> points;
};

} // namespace rocks::ignis
