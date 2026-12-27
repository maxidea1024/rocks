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

// 홀로 남은 이웃은 지우지 않는다(UE bDeleteLooseEnds의 기본값).
constexpr bool SplineDeletesLooseEnds = false;

} // namespace

TerrainSplineDeletion::TerrainSplineDeletion(TerrainSplineEdit&& edit,
                                             TerrainSplineIndices&& chosen,
                                             StringView title) noexcept
    : edit_(Move(edit)), chosen_(Move(chosen)), title_(title) {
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

        hasDeleted_ = true;
    }

    return Result<bool>::Success(false);
}

Result<void> TerrainSplineDeletion::Answer(TerrainSplineJoinAnswer answer) noexcept {
    if (next_ >= chosen_.points.Size()) {
        return Result<void>::Success();
    }

    const uint32 point = chosen_.points[next_++];
    if (answer == TerrainSplineJoinAnswer::Keep) {
        return Result<void>::Success();
    }

    hasDeleted_ = true;
    return edit_.DeletePoint(point, answer == TerrainSplineJoinAnswer::Join,
                             SplineDeletesLooseEnds);
}

bool TerrainSplineDeletion::Finish(TerrainSplineEditing& editing) noexcept {
    for (const uint32 segment : chosen_.segments) {
        if (!edit_.HasSegment(segment)) {
            continue; // 점과 함께 지웠다
        }

        hasDeleted_ = true;
        if (const auto deleted = edit_.DeleteSegment(segment, SplineDeletesLooseEnds); !deleted) {
            Log::Error(LogTerrainEditor, "\"{Title}\" failed and nothing was changed: {Error}",
                       title_, ErrorCodeName(deleted.Error()));
            return false;
        }
    }

    if (!hasDeleted_) {
        return false;
    }

    const TerrainSplineIndices none;
    return editing.Commit(edit_, title_, &none);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
