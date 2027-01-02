#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/CancelToken.h>
#include <Core/Result.h>
#include <FoliageTools/Spawn/FoliageSimulatedTile.h>
#include <FoliageTools/Spawn/FoliageSpawnPlan.h>

namespace rocks {

// 타일 하나에 넘을 수 없는 식물과 씨앗의 수다.
struct FoliageSpawnLimits {
    usize plants = 1000000;
    uint64 seeds = 20000000;
};

// 타일 하나의 숲을 자라게 한다(Docs/Design/Foliage 13.3절 — UE UProceduralFoliageTile). 씨앗을
// 뿌리고, 단계마다 자라고 퍼지며, 겹치면 약한 쪽을 없앤다. 그늘에서 싹트는 종류는 나머지가 다 자란
// 뒤에 한다.
//
// 같은 plan과 variant는 언제나, 어느 플랫폼에서나 같은 결과다. World도 객체도 보지 않는다.
//
// 오류: 취소 Cancelled, limits를 넘음 CapacityExceeded(crowdedType이 있으면 가장 많은 종류의 번호를
// 적는다), 할당 실패.
//
// 스레드: 아무 스레드에서나 부른다. 여러 타일을 동시에 돌려도 된다.
//
// 사용 예:
//   auto tile = SimulateFoliageTile(plan, variant, cancel.Token());
ROCKS_FOLIAGETOOLS_API Result<FoliageSimulatedTile>
SimulateFoliageTile(const FoliageSpawnPlan& plan, uint32 variant, const CancelToken& cancel = {},
                    const FoliageSpawnLimits& limits = {}, uint32* crowdedType = nullptr) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
