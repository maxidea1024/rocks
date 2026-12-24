// 고른 spline 지우기(Docs/Design/Terrain 8.12.5절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../TerrainEditorLog.h"
#include "TerrainSplineDeletion.h"
#include "TerrainSplineEditing.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>

namespace rocks {

namespace {

constexpr StringView SplineDeleteTitle = "Delete Terrain Splines";
// 홀로 남은 이웃은 지우지 않는다(UE bDeleteLooseEnds의 기본값).
constexpr bool SplineDeletesLooseEnds = false;

} // namespace

TerrainSplineDeletion::TerrainSplineDeletion(TerrainSplineEdit&& edit,
                                             TerrainSplineIndices&& chosen) noexcept
    : edit_(Move(edit)), chosen_(Move(chosen)) {
}

Result<bool> TerrainSplineDeletion::Advance() noexcept {
    for (; next_ < chosen_.points.Size(); ++next_) {
        const uint32 point = chosen_.points[next_];
        if (!edit_.HasPoint(point)) {
            continue;
        }

        if (edit_.CanJoinNeighbors(point)) {
            return Result<bool>::Success(true);
        }

        if (auto deleted = edit_.DeletePoint(point, false, SplineDeletesLooseEnds); !deleted) {
            return Result<bool>::Failure(deleted.Error());
        }
    }

    return Result<bool>::Success(false);
}

Result<void> TerrainSplineDeletion::Answer(TerrainSplineJoinAnswer answer) noexcept {
    if (next_ >= chosen_.points.Size()) {
        return Result<void>::Success();
    }

    const uint32 point = chosen_.points[next_++];
    return answer == TerrainSplineJoinAnswer::Keep
               ? Result<void>::Success()
               : edit_.DeletePoint(point, answer == TerrainSplineJoinAnswer::Join,
                                   SplineDeletesLooseEnds);
}

bool TerrainSplineDeletion::Finish(TerrainSplineEditing& editing) noexcept {
    for (const uint32 segment : chosen_.segments) {
        const auto deleted = edit_.HasSegment(segment)
                                 ? edit_.DeleteSegment(segment, SplineDeletesLooseEnds)
                                 : Result<void>::Success();
        if (!deleted) {
            Log::Error(LogTerrainEditor, "\"{Title}\" failed and nothing was changed: {Error}",
                       SplineDeleteTitle, ErrorCodeName(deleted.Error()));
            return false;
        }
    }

    const TerrainSplineIndices none;
    return editing.Commit(edit_, SplineDeleteTitle, &none);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
