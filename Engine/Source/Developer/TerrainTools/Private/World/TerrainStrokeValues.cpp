// 붓 도구들이 함께 쓰는 붓 값(Docs/Design/Terrain 8.9.6절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainStrokeValues.h"

#include <Core/Error.h>
#include <Core/Guid.h>
#include <Core/Math/MathUtility.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainTools/Brush/TerrainCircleBrush.h>
#include <TerrainTools/World/TerrainSculptValues.h>
#include <TerrainTools/World/TerrainStrokeBrush.h>
#include <TerrainTools/World/TerrainWorldEdit.h>
#include <World/World.h>

namespace rocks {

Result<void> TerrainStrokeValues::Evaluate(World& world, const Guid& terrainGuid,
                                           const TerrainSculptValues& values,
                                           const TerrainStrokeBrush& brush,
                                           Span<const TerrainBrushPosition> positions,
                                           bool appliesRegion) noexcept {
    if (!values.IsValid()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto* subsystem = world.GetSubsystem<TerrainWorldSubsystem>();
    space = subsystem != nullptr ? TerrainBrushSpace::Of(*subsystem, terrainGuid)
                                 : Optional<TerrainBrushSpace>();
    if (!space) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const double spacing = space->VertexSpacing();
    if (!(spacing > 0.0)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    TerrainCircleBrush circle;
    circle.radius = static_cast<float>(static_cast<double>(values.brushRadius) / spacing);
    circle.falloff = values.brushFalloff;
    circle.shape = values.brushShape;
    if (auto evaluated = brush.Evaluate(circle, positions, *space, amounts); !evaluated) {
        return evaluated;
    }

    return appliesRegion && values.usesRegion
               ? amounts.ApplyMask(space->info->Selection(), values.invertsRegion)
               : Result<void>::Success();
}

bool TerrainStrokeValues::HasVertex(const TerrainInfo& info, IntVec2 vertex) noexcept {
    const int32 quads = info.ComponentSizeQuads();
    const IntVec2 first = TerrainWorldEdit::FirstKey({vertex, vertex}, quads);
    const IntVec2 last = TerrainWorldEdit::LastKey({vertex, vertex}, quads);
    for (int32 y = first.y; y <= last.y; ++y) {
        for (int32 x = first.x; x <= last.x; ++x) {
            if (!info.FindComponent(IntVec2(x, y)).IsNull()) {
                return true;
            }
        }
    }

    return false;
}

void TerrainStrokeValues::Include(IntRect& rect, IntVec2 vertex) noexcept {
    const IntVec2 next(vertex.x + 1, vertex.y + 1);
    if (rect.IsEmpty()) {
        rect = IntRect(vertex, next);
        return;
    }

    rect.min = IntVec2(math::Min(rect.min.x, vertex.x), math::Min(rect.min.y, vertex.y));
    rect.max = IntVec2(math::Max(rect.max.x, next.x), math::Max(rect.max.y, next.y));
}

IntRect TerrainStrokeValues::Unite(const IntRect& left, const IntRect& right) noexcept {
    if (left.IsEmpty() || right.IsEmpty()) {
        return left.IsEmpty() ? right : left;
    }

    return IntRect(IntVec2(math::Min(left.min.x, right.min.x), math::Min(left.min.y, right.min.y)),
                   IntVec2(math::Max(left.max.x, right.max.x), math::Max(left.max.y, right.max.y)));
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
