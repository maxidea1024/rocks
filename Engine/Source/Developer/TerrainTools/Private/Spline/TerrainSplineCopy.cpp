// 지형에서 지형으로 spline 옮기기(Docs/Design/Terrain 8.12.6절).
#include "TerrainSplineCopy.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainToolsLog.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Text/StringView.h>
#include <Terrain/Splines/TerrainSplineNetwork.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/Edit/TerrainChangeSink.h>
#include <TerrainTools/Spline/TerrainSplineEdit.h>
#include <World/World.h>

namespace rocks {

namespace {

Result<void> SplineCopyFailed(StringView what, ErrorCode error) noexcept {
    Log::Error(LogTerrainTools, "Cannot copy the splines of a terrain: {What} failed: {Error}",
               what, ErrorCodeName(error));
    return Result<void>::Failure(error);
}

// 0부터 count - 1까지다.
Result<void> ListSplineIndices(usize count, Array<uint32>& out) noexcept {
    if (auto reserved = out.TryReserve(count); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < count; ++index) {
        (void)out.TryPushBack(static_cast<uint32>(index));
    }

    return Result<void>::Success();
}

// 결과는 건너뛴 손상된 것의 수다.
Result<usize> CopyAllSplines(const TerrainSplineEdit& from, TerrainSplineNetwork& out) noexcept {
    Array<uint32> points(TerrainAllocator());
    Array<uint32> segments(TerrainAllocator());
    if (auto listed = ListSplineIndices(from.Network().points.Size(), points); !listed) {
        return Result<usize>::Failure(listed.Error());
    }

    if (auto listed = ListSplineIndices(from.Network().segments.Size(), segments); !listed) {
        return Result<usize>::Failure(listed.Error());
    }

    return from.CopyPart(points.View(), segments.View(), out);
}

} // namespace

Result<void> CopyTerrainSplines(World& world, ObjectHandle from, ObjectHandle to,
                                TerrainChangeSink& sink) noexcept {
    auto source = TerrainSplineEdit::Open(world, from, nullptr);
    if (!source) {
        return SplineCopyFailed("reading them", source.Error());
    }

    TerrainSplineNetwork copied;
    const auto dropped = CopyAllSplines(source.Value(), copied);
    if (!dropped) {
        return SplineCopyFailed("copying their values", dropped.Error());
    }

    if (dropped.Value() != 0) {
        Log::Warning(LogTerrainTools,
                     "Skipped {Count} damaged spline points and segments while copying the "
                     "splines of a terrain",
                     dropped.Value());
    }

    if (copied.points.IsEmpty()) {
        return Result<void>::Success();
    }

    auto target = TerrainSplineEdit::Open(world, to, nullptr);
    if (!target) {
        return SplineCopyFailed("opening the new terrain", target.Error());
    }

    if (auto placed = target.Value().PlaceLike(source.Value()); !placed) {
        return SplineCopyFailed("placing them", placed.Error());
    }

    if (auto added = target.Value().AddNetwork(copied); !added) {
        return SplineCopyFailed("adding them", added.Error());
    }

    auto applied = target.Value().Apply(sink);
    return applied ? Result<void>::Success() : SplineCopyFailed("writing them", applied.Error());
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
