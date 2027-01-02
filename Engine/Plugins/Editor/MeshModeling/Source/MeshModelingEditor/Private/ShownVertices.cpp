#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "ShownVertices.h"

#include <DynamicMesh/DynamicMesh.h>

namespace rocks::editor {

ShownVertices::ShownVertices(Allocator& allocator) noexcept
    : weights_(allocator), colors_(allocator), positions_(allocator), movedAt_(allocator) {
}

void ShownVertices::ClearChanges() noexcept {
    weights_.Clear();
    colors_.Clear();
}

void ShownVertices::Reset() noexcept {
    ClearChanges();
    hasPositions_ = false;
}

Result<void> ShownVertices::SetPositions(const DynamicMesh& posed) noexcept {
    const bool isFirst = !hasPositions_;
    hasPositions_ = false;
    if (isFirst) {
        movedAt_.Clear();
    }

    auto sized = positions_.TryResize(posed.VertexIdLimit());
    if (sized) {
        sized = movedAt_.TryResize(posed.VertexIdLimit());
    }

    if (!sized) {
        return sized;
    }

    ++revision_;
    for (const uint32 vertex : posed.Vertices()) {
        const Vec3d& position = posed.Position(vertex);
        if (isFirst || !(positions_[vertex] == position)) {
            positions_[vertex] = position;
            movedAt_[vertex] = revision_;
        }
    }

    if (isFirst) {
        firstRevision_ = revision_;
    }

    hasPositions_ = true;
    return Result<void>::Success();
}

void ShownVertices::UpdatePositions(const DynamicMesh& posed,
                                    Span<const uint32> vertices) noexcept {
    if (!hasPositions_ || vertices.IsEmpty()) {
        return;
    }

    ++revision_;
    for (const uint32 vertex : vertices) {
        positions_[vertex] = posed.Position(vertex);
        movedAt_[vertex] = revision_;
    }
}

Result<uint64> ShownVertices::Read(uint64 revision, Array<Vec3d>& positions,
                                   Array<uint32>& moved) const noexcept {
    moved.Clear();
    if (!hasPositions_) {
        return Result<uint64>::Failure(ErrorCode::NotReady);
    }

    if (revision == revision_) {
        return Result<uint64>::Success(revision_);
    }

    const bool isWhole = revision < firstRevision_ || positions.Size() != positions_.Size();
    if (auto sized = positions.TryResize(positions_.Size()); !sized) {
        return Result<uint64>::Failure(sized.Error());
    }

    for (uint32 vertex = 0; vertex < positions_.Size(); ++vertex) {
        // 0은 빈 번호다.
        if (movedAt_[vertex] == 0 || (!isWhole && movedAt_[vertex] <= revision)) {
            continue;
        }

        positions[vertex] = positions_[vertex];
        if (auto added = moved.TryPushBack(vertex); !added) {
            return Result<uint64>::Failure(added.Error());
        }
    }

    return Result<uint64>::Success(revision_);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
