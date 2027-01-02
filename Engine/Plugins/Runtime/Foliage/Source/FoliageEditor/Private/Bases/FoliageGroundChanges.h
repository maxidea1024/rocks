#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Foliage/FoliageAllocator.h>
#include <Terrain/World/TerrainHeightsArea.h>

namespace rocks {

struct TerrainHeightsChange;

// 지형마다 땅이 바뀐 곳을 모은다(Docs/Design/Foliage 12.6절). 지형의 칸마다 사각형 하나로 합치므로
// 여러 번 바뀌어도 칸의 수를 넘게 늘지 않는다.
//
// 사용 예:
//   if (auto added = changes.Add(change, info.ComponentSizeQuads()); !added) { ... }
//   for (const FoliageGroundChanges::Ground& ground : changes.Grounds()) { ... }
class FoliageGroundChanges {
public:
    struct Ground {
        Guid terrain{};
        Array<TerrainHeightsArea> areas{FoliageAllocator()};
        // 지형의 칸으로 areas의 번호를 찾는다.
        HashMap<uint64, usize> numbers{FoliageAllocator()};
    };

    // componentQuads는 지형 컴포넌트 한 변의 칸 수다(1 이상). 오류: 할당 실패. 앞의 것은 남는다.
    Result<void> Add(const TerrainHeightsChange& change, int32 componentQuads) noexcept;

    void Clear() noexcept {
        grounds_.Clear();
    }

    bool IsEmpty() const noexcept {
        return grounds_.IsEmpty();
    }

    Span<const Ground> Grounds() const noexcept {
        return grounds_.View();
    }

private:
    Array<Ground> grounds_{FoliageAllocator()};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
