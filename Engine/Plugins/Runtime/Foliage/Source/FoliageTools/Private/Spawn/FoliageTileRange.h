#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Math/IntVector.h>
#include <Core/Math/Rect.h>
#include <Core/Result.h>

namespace rocks {

// 좌표의 반올림 때문에 이웃을 놓치지 않게 더 보는 거리(cm)다.
inline constexpr double FoliageJoinSlack = 1.0;

// 상자에 닿는 타일의 범위다. 두 끝이 모두 든다.
struct FoliageTileRange {
    // area를 margin(cm)만큼 넓혀 구한다. 오류: 쓸 수 없는 area InvalidArgument, 번호로 적을 수 없이
    // 멂 Overflow.
    static Result<FoliageTileRange> Make(const Box2<double>& area, double margin,
                                         double tileSize) noexcept;

    uint64 Count() const noexcept {
        return static_cast<uint64>(static_cast<int64>(last.x) - first.x + 1) *
               static_cast<uint64>(static_cast<int64>(last.y) - first.y + 1);
    }

    IntVec2 first{};
    IntVec2 last{};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
