// 상자에 닿는 타일의 범위(Docs/Design/Foliage 13.4절).
#include "FoliageTileRange.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Error.h>
#include <Core/Math/MathUtility.h>

namespace rocks {

namespace {

// 이보다 먼 타일은 다루지 않는다. 둘레의 타일을 더해도 int32를 넘지 않는다.
constexpr double FoliageFarthestTile = 1073741824.0;

} // namespace

Result<FoliageTileRange> FoliageTileRange::Make(const Box2<double>& area, double margin,
                                                double tileSize) noexcept {
    using Out = Result<FoliageTileRange>;
    if (!area.IsValid()) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    const double values[] = {math::Floor((area.min.x - margin) / tileSize),
                             math::Floor((area.min.y - margin) / tileSize),
                             math::Floor((area.max.x + margin) / tileSize),
                             math::Floor((area.max.y + margin) / tileSize)};
    for (const double value : values) {
        if (!(math::Abs(value) < FoliageFarthestTile)) {
            return Out::Failure(ErrorCode::Overflow);
        }
    }

    FoliageTileRange range;
    range.first = IntVec2(static_cast<int32>(values[0]), static_cast<int32>(values[1]));
    range.last = IntVec2(static_cast<int32>(values[2]), static_cast<int32>(values[3]));
    return Out::Success(range);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
