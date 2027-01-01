#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Foliage/FoliageAllocator.h>
#include <FoliageTools/Search/FoliageInstanceKey.h>
#include <FoliageTools/Spawn/FoliageSpawnedVolume.h>

namespace rocks {

class FoliageChangeSink;
struct FoliagePaintSettings;
class World;

// 볼륨들의 지금 식생과 새로 심을 것의 차이다(Docs/Design/Foliage 13.7절). 칸, 종류, 자세, 깃발,
// 바닥이 모두 같은 식생은 그대로 둔다. 그래서 같은 값으로 다시 뿌리면 비어 있고, 남는 식생의 번호와
// 색이 바뀌지 않는다.
//
// 사용 예:
//   auto difference = FoliageSpawnDifference::Make(world, sink, volumes, settings);
//   if (difference && !difference.Value().IsEmpty()) {
//       auto stroke = FoliageStroke::Begin(world, sink, search, Move(settings), 0);
//       auto replaced = stroke.Value().Replace(volumes, difference.Value());
//       auto finished = stroke.Value().Finish();
//   }
struct ROCKS_FOLIAGETOOLS_API FoliageSpawnDifference {
    // 새로 심을 것 하나다: volumes[volume].plants[plant].
    struct Addition {
        uint32 volume = 0;
        uint32 plant = 0;
    };

    // 레벨을 바꾸지 않는다. 답은 다음에 World를 바꿀 때까지만 맞다. 칸을 고를 때 settings의
    // gridSize, runtimeGrid, worldLayers를 쓴다. 오류: FoliageVolume이 아닌 것이 있거나
    // 같은 볼륨이 둘이거나 종류의 번호가 틀림 InvalidArgument, World에 식생이 없음
    // DependencyFailed, 할당 실패.
    static Result<FoliageSpawnDifference> Make(World& world, FoliageChangeSink& sink,
                                               Span<const FoliageSpawnedVolume> volumes,
                                               const FoliagePaintSettings& settings) noexcept;

    bool IsEmpty() const noexcept {
        return removed.IsEmpty() && added.IsEmpty();
    }

    Array<FoliageInstanceKey> removed{FoliageAllocator()};
    // volumes의 차례, plants의 차례다.
    Array<Addition> added{FoliageAllocator()};
    usize kept = 0;
    // 읽기 전용 레벨의 것이라 지우거나 심지 못하는 수다.
    usize refusedByLevel = 0;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
