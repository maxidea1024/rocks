#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <Foliage/FoliageAllocator.h>
#include <Terrain/World/TerrainHeightsArea.h>

namespace rocks {

class FoliageTerrainGround;

// 지형에서 땅의 모양이 바뀐 곳이다. 지형의 칸마다 사각형이 하나씩 오므로 지형 전체가 바뀌면 수천
// 개다. 식생마다 모두 견주지 않게 지형의 칸으로 나눠 둔다.
class FoliageTerrainAreas {
public:
    // areas에 사방 한 칸을 넓힌 것이다. 정점이 바뀌면 둘레의 면까지 기울기가 바뀐다. 오류: 할당
    // 실패.
    static Result<FoliageTerrainAreas> Make(const FoliageTerrainGround& ground,
                                            Span<const TerrainHeightsArea> areas) noexcept;

    // 지형 공간의 자리가 바뀐 곳인지다. ground는 Make에 준 것이다.
    bool Contains(const FoliageTerrainGround& ground, const Vec3d& local) const noexcept;

private:
    static constexpr usize NoItem = NumericLimits<usize>::Max();

    // 지형의 칸 하나에 걸친 사각형이다.
    struct Item {
        TerrainHeightsArea area;
        // 같은 칸의 다음 것이다. 없으면 NoItem이다.
        usize next = NoItem;
    };

    static uint64 KeyNumber(const IntVec2& key) noexcept {
        return static_cast<uint64>(static_cast<uint32>(key.x)) << 32u |
               static_cast<uint64>(static_cast<uint32>(key.y));
    }

    Array<Item> items_{FoliageAllocator()};
    // 칸의 번호로 items_의 처음 것을 찾는다.
    HashMap<uint64, usize> firsts_{FoliageAllocator()};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
