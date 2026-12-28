#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Rect.h>
#include <Core/Result.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

// 누름 하나가 칠 layer 하나의 정점마다 갖는 시작 값과 받은 붓 값의 합이다(Docs/Design/Terrain
// 8.10.2절 — UE TotalInfluenceMap과 OriginalData). 지나간 타일만 갖는다.
//
// 사용 예:
//   REQUIRE(start.Cover(brush.bounds));
//   const uint8 source = start.Visit(IntVec2(x, y), weight, brushValue);
//   weight = TerrainPaint::Raise(source, weight, amount);
class TerrainPaintStart final {
public:
    // rect의 정점을 담을 타일을 마련한다. 오류: 할당 실패(있던 값은 그대로다).
    Result<void> Cover(const IntRect& rect) noexcept;

    // 처음이면 current를 시작 값으로 적는다. 시작 값에서 current로, 앞 적용들까지 받은 붓 값만큼
    // 다가간 소스를 돌려주고 brush를 합에 더한다. Cover한 정점이어야 한다(계약).
    uint8 Visit(IntVec2 vertex, uint8 current, float brush) noexcept;

private:
    // 타일 한 변의 정점 수다.
    static constexpr int32 TileSide = 256;

    struct Tile {
        IntVec2 key;
        Array<uint8> original{TerrainAllocator()};
        // 아직 지나가지 않은 정점은 음수다.
        Array<float> influence{TerrainAllocator()};
    };

    static IntVec2 TileOf(IntVec2 vertex) noexcept;

    Tile* FindTile(IntVec2 key) noexcept;

    Array<Tile> tiles_{TerrainAllocator()};
    // 앞에서 찾은 타일의 번호다.
    usize last_ = 0;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
