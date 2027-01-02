#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Result.h>
#include <Foliage/FoliageAllocator.h>
#include <FoliageTools/Spawn/FoliageSpawnTypeValues.h>

namespace rocks {

class FoliageSpawner;

// 숲 하나의 값이다(Docs/Design/Foliage 13.3절): FoliageSpawner와 그 타입들의 사본이다. 타일의
// 모의와 이어 붙이기가 이것만 본다.
//
// 사용 예:
//   auto plan = FoliageSpawnPlan::Make(spawner);
//   for (...) { auto added = plan.Value().AddType(Move(values)); }
//   auto tile = SimulateFoliageTile(plan.Value(), plan.Value().VariantOf(IntVec2(3, -1)));
//
// 스레드: 다 채운 뒤에는 여러 스레드가 함께 읽는다.
struct ROCKS_FOLIAGETOOLS_API FoliageSpawnPlan {
    // spawner의 값만 베낀다. 타입은 AddType으로 차례대로 더한다. 오류: 쓸 수 없는 값
    // InvalidArgument.
    static Result<FoliageSpawnPlan> Make(const FoliageSpawner& spawner) noexcept;

    // 타입을 더한다. 이미 있는 타입이면 AlreadyExists이고 그대로다. 오류: 할당 실패.
    Result<void> AddType(FoliageSpawnTypeValues&& type) noexcept;

    // 격자의 tile 칸에 놓는 타일의 종류다(0 이상 uniqueTiles 미만).
    uint32 VariantOf(const IntVec2& tile) const noexcept;

    // 가장 큰 식물의 반지름이다. 두 식물은 이것의 두 배보다 멀면 서로 보지 않는다.
    double LargestReach() const noexcept;

    int32 randomSeed = 0;
    double tileSize = 0.0;
    uint32 uniqueTiles = 1;
    Array<FoliageSpawnTypeValues> types{FoliageAllocator()};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
