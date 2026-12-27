// edit layer weight의 읽기와 쓰기(Docs/Design/Terrain 8.9.7절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainLayerWeights.h"
#include "TerrainSculptAccess.h"
#include "TerrainStrokeValues.h"

#include <Core/Error.h>
#include <Core/Move.h>
#include <TerrainTools/Edit/TerrainEditData.h>
#include <TerrainTools/World/TerrainWorldEdit.h>

namespace rocks {

Result<TerrainLayerWeights> TerrainLayerWeights::Read(const TerrainWorldEdit& edit,
                                                      const Guid& layerGuid,
                                                      const AssetId& layerInfo,
                                                      const IntRect& rect) noexcept {
    using ReadResult = Result<TerrainLayerWeights>;
    if (rect.IsEmpty()) {
        return ReadResult::Failure(ErrorCode::InvalidArgument);
    }

    TerrainLayerWeights out;
    out.layerGuid_ = layerGuid;
    out.layerInfo_ = layerInfo;
    out.bounds_ = rect;
    if (auto resized = out.weights_.TryResize(static_cast<usize>(rect.Area())); !resized) {
        return ReadResult::Failure(resized.Error());
    }

    auto read = edit.Data().ReadWeights(layerGuid, layerInfo, TerrainSculptAccess::Inclusive(rect),
                                        out.weights_.View());
    if (!read) {
        return ReadResult::Failure(read.Error());
    }

    out.hasGaps_ = read.Value().skippedVertices > 0;
    if (auto kept = out.original_.TryAppend(out.weights_.View()); !kept) {
        return ReadResult::Failure(kept.Error());
    }

    return ReadResult::Success(Move(out));
}

Result<IntRect> TerrainLayerWeights::Write(TerrainWorldEdit& edit) const noexcept {
    using WriteResult = Result<IntRect>;
    IntRect changed;
    for (int32 y = bounds_.min.y; y < bounds_.max.y; ++y) {
        for (int32 x = bounds_.min.x; x < bounds_.max.x; ++x) {
            const usize index = IndexOf(x, y);
            if (weights_[index] != original_[index] &&
                (!hasGaps_ || HasVertex(edit, IntVec2(x, y)))) {
                TerrainStrokeValues::Include(changed, IntVec2(x, y));
            }
        }
    }

    if (changed.IsEmpty()) {
        return WriteResult::Success(changed);
    }

    // 기록이 커지지 않게 달라진 사각형만 쓴다.
    Array<uint8> written(TerrainAllocator());
    if (auto reserved = written.TryReserve(static_cast<usize>(changed.Area())); !reserved) {
        return WriteResult::Failure(reserved.Error());
    }

    for (int32 y = changed.min.y; y < changed.max.y; ++y) {
        for (int32 x = changed.min.x; x < changed.max.x; ++x) {
            (void)written.TryPushBack(weights_[IndexOf(x, y)]); // 자리를 확보했다
        }
    }

    if (auto wrote = edit.Data().WriteWeights(
            layerGuid_, layerInfo_, TerrainSculptAccess::Inclusive(changed), written.View());
        !wrote) {
        return WriteResult::Failure(wrote.Error());
    }

    return WriteResult::Success(changed);
}

bool TerrainLayerWeights::HasVertex(const TerrainWorldEdit& edit, IntVec2 vertex) noexcept {
    const int32 quads = edit.ComponentSizeQuads();
    const IntVec2 first = TerrainWorldEdit::FirstKey({vertex, vertex}, quads);
    const IntVec2 last = TerrainWorldEdit::LastKey({vertex, vertex}, quads);
    for (int32 y = first.y; y <= last.y; ++y) {
        for (int32 x = first.x; x <= last.x; ++x) {
            if (edit.HasComponent(IntVec2(x, y))) {
                return true;
            }
        }
    }

    return false;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
