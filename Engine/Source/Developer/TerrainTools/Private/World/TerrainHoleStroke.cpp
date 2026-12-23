// 구멍을 내는 붓(Docs/Design/Terrain 8.9.6절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainToolsLog.h"
#include "TerrainSculptAccess.h"
#include "TerrainStrokeValues.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Guid.h>
#include <Core/Math/MathUtility.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/TerrainEngineAssetIds.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainMergeKind.h>
#include <TerrainTools/Edit/TerrainEditData.h>
#include <TerrainTools/World/TerrainHoleStroke.h>
#include <TerrainTools/World/TerrainStrokeBrush.h>
#include <TerrainTools/World/TerrainWorldEdit.h>
#include <World/World.h>

namespace rocks {

namespace {

constexpr uint8 HoleWeight = 255;

Result<IntRect> HoleFailed(const Guid& terrain, StringView what, ErrorCode error) noexcept {
    Log::Error(LogTerrainTools, "Terrain {Terrain} visibility stroke could not {What}: {Error}",
               terrain, what, ErrorCodeName(error));
    return Result<IntRect>::Failure(error);
}

// component가 가진 정점(양 끝 줄 포함) 가운데 붓이 듣는 것이 있는지다.
bool HoleBrushTouches(const TerrainBrushValues& amounts, IntVec2 key, int32 quads) noexcept {
    const IntVec2 low(key.x * quads, key.y * quads);
    const int32 minX = math::Max(low.x, amounts.bounds.min.x);
    const int32 minY = math::Max(low.y, amounts.bounds.min.y);
    const int32 maxX = math::Min(low.x + quads + 1, amounts.bounds.max.x);
    const int32 maxY = math::Min(low.y + quads + 1, amounts.bounds.max.y);
    for (int32 y = minY; y < maxY; ++y) {
        for (int32 x = minX; x < maxX; ++x) {
            if (amounts.At(x, y) > 0.0f) {
                return true;
            }
        }
    }

    return false;
}

} // namespace

Result<IntRect> TerrainHoleStroke::Apply(World& world, const TerrainSculptValues& values,
                                         const TerrainStrokeBrush& brush,
                                         Span<const TerrainBrushPosition> positions,
                                         TerrainChangeSink& sink) const noexcept {
    using ApplyResult = Result<IntRect>;
    if (auto checked = TerrainSculptAccess::Check(world, terrainGuid_, layerGuid_); !checked) {
        return ApplyResult::Failure(checked.Error());
    }

    TerrainStrokeValues stroke;
    if (auto made = stroke.Evaluate(world, terrainGuid_, values, brush, positions, true); !made) {
        return ApplyResult::Failure(made.Error());
    }

    const TerrainBrushValues& amounts = stroke.amounts;
    if (amounts.IsEmpty()) {
        return ApplyResult::Success(IntRect{});
    }

    IntRect changed;
    {
        const TerrainVertexRect vertices = TerrainSculptAccess::Inclusive(amounts.bounds);
        auto opened = TerrainWorldEdit::Open(world, terrainGuid_, vertices, sink);
        if (!opened) {
            return HoleFailed(terrainGuid_, "open the terrain", opened.Error());
        }

        Array<uint8> weights(TerrainAllocator());
        if (auto resized = weights.TryResize(amounts.values.Size()); !resized) {
            return ApplyResult::Failure(resized.Error());
        }

        TerrainWorldEdit& edit = opened.Value();
        auto read =
            edit.Data().ReadWeights(layerGuid_, EngineTerrainHoleLayerId, vertices, weights.View());
        if (!read) {
            return HoleFailed(terrainGuid_, "read the holes", read.Error());
        }

        const uint8 target = positions[positions.Size() - 1].isInverted ? 0 : HoleWeight;
        for (int32 y = amounts.bounds.min.y; y < amounts.bounds.max.y; ++y) {
            for (int32 x = amounts.bounds.min.x; x < amounts.bounds.max.x; ++x) {
                uint8& weight = weights[amounts.IndexOf(x, y)];
                const bool isTouched = amounts.At(x, y) > 0.0f && weight != target;
                if (!isTouched || !TerrainStrokeValues::HasVertex(*stroke.space->info, {x, y})) {
                    continue;
                }

                weight = target;
                TerrainStrokeValues::Include(changed, IntVec2(x, y));
            }
        }

        if (changed.IsEmpty()) {
            return ApplyResult::Success(changed);
        }

        // 기록이 커지지 않게 달라진 사각형만 쓴다.
        Array<uint8> written(TerrainAllocator());
        if (auto reserved = written.TryReserve(static_cast<usize>(changed.Area())); !reserved) {
            return ApplyResult::Failure(reserved.Error());
        }

        for (int32 y = changed.min.y; y < changed.max.y; ++y) {
            for (int32 x = changed.min.x; x < changed.max.x; ++x) {
                (void)written.TryPushBack(weights[amounts.IndexOf(x, y)]); // 자리를 확보했다
            }
        }

        if (auto wrote =
                edit.Data().WriteWeights(layerGuid_, EngineTerrainHoleLayerId,
                                         TerrainSculptAccess::Inclusive(changed), written.View());
            !wrote) {
            return HoleFailed(terrainGuid_, "write the holes", wrote.Error());
        }
    }

    if (auto requested = TerrainSculptAccess::RequestMerges(world, terrainGuid_, changed,
                                                            TerrainMergeKind::Weightmap);
        !requested) {
        return HoleFailed(terrainGuid_, "request the merge of a changed component",
                          requested.Error());
    }

    return ApplyResult::Success(changed);
}

Result<void> TerrainHoleStroke::FindComponents(World& world, const TerrainSculptValues& values,
                                               const TerrainStrokeBrush& brush,
                                               Span<const TerrainBrushPosition> positions,
                                               Array<ObjectHandle>& out) const noexcept {
    out.Clear();
    TerrainStrokeValues stroke;
    if (auto made = stroke.Evaluate(world, terrainGuid_, values, brush, positions, true); !made) {
        return made;
    }

    if (stroke.amounts.IsEmpty()) {
        return Result<void>::Success();
    }

    const int32 quads = stroke.space->quads;
    const TerrainVertexRect vertices = TerrainSculptAccess::Inclusive(stroke.amounts.bounds);
    const IntVec2 first = TerrainWorldEdit::FirstKey(vertices, quads);
    const IntVec2 last = TerrainWorldEdit::LastKey(vertices, quads);
    for (int32 y = first.y; y <= last.y; ++y) {
        for (int32 x = first.x; x <= last.x; ++x) {
            const ObjectHandle component = stroke.space->info->FindComponent(IntVec2(x, y));
            if (component.IsNull() || !HoleBrushTouches(stroke.amounts, IntVec2(x, y), quads)) {
                continue;
            }

            if (auto added = out.TryPushBack(component); !added) {
                out.Clear();
                return added;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
