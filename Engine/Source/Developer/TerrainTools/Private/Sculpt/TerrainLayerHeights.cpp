// edit layer 높이의 격자 읽기와 쓰기(Docs/Design/Terrain 8.9.2절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Edit/TerrainEditHeightReader.h"
#include "../Edit/TerrainGridReading.h"

#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/TerrainHeightCodec.h>
#include <TerrainTools/Edit/TerrainEditData.h>
#include <TerrainTools/Sculpt/TerrainLayerHeights.h>
#include <TerrainTools/World/TerrainWorldEdit.h>

namespace rocks {

namespace {

// 정점을 가진 component가 있는지다. 칸 경계의 정점은 이웃 칸도 갖는다.
bool LayerHeightsIsOwned(const TerrainWorldEdit& edit, IntVec2 vertex) noexcept {
    const int32 quads = edit.ComponentSizeQuads();
    const IntVec2 first = TerrainWorldEdit::FirstKey({vertex, vertex}, quads);
    const IntVec2 last = TerrainWorldEdit::LastKey({vertex, vertex}, quads);
    return edit.HasComponent(first) || edit.HasComponent(last) ||
           edit.HasComponent(IntVec2(first.x, last.y)) ||
           edit.HasComponent(IntVec2(last.x, first.y));
}

// 끝 정점을 넣는 사각형으로 바꾼다. 빈 사각형이 아니어야 한다.
TerrainVertexRect LayerHeightsInclusive(const IntRect& rect) noexcept {
    return {rect.min, IntVec2(rect.max.x - 1, rect.max.y - 1)};
}

} // namespace

Result<TerrainLayerHeights> TerrainLayerHeights::Read(const TerrainWorldEdit& edit,
                                                      const Guid& layerGuid, const IntRect& rect,
                                                      bool isCombined) noexcept {
    using ReadResult = Result<TerrainLayerHeights>;
    TerrainLayerHeights out;
    out.layerGuid_ = layerGuid;
    out.isCombined_ = isCombined;
    out.layerIndex_ = edit.LayerCount();
    for (usize index = 0; index < edit.LayerCount(); ++index) {
        if (edit.LayerAt(index).state.layerGuid == layerGuid) {
            out.layerIndex_ = index;
        }
    }

    if (out.layerIndex_ == edit.LayerCount()) {
        return ReadResult::Failure(ErrorCode::InvalidArgument);
    }

    const TerrainEditHeightReader reader(edit, layerGuid,
                                         isCombined ? TerrainHeightReadKind::Combined
                                                    : TerrainHeightReadKind::Layer);
    auto read = ReadTerrainGrid(edit, reader, rect, out.grid_);
    if (!read) {
        return ReadResult::Failure(read.Error());
    }

    out.hasGaps_ = read.Value();
    if (auto kept = out.original_.TryAppend(out.grid_.heights.View()); !kept) {
        return ReadResult::Failure(kept.Error());
    }

    return ReadResult::Success(Move(out));
}

Result<IntRect> TerrainLayerHeights::Write(TerrainWorldEdit& edit) const noexcept {
    using WriteResult = Result<IntRect>;
    IntRect changed;
    for (int32 y = grid_.bounds.min.y; y < grid_.bounds.max.y; ++y) {
        for (int32 x = grid_.bounds.min.x; x < grid_.bounds.max.x; ++x) {
            const usize index = grid_.IndexOf(x, y);
            if (grid_.heights[index] == original_[index] ||
                (hasGaps_ && !LayerHeightsIsOwned(edit, IntVec2(x, y)))) {
                continue;
            }

            if (changed.IsEmpty()) {
                changed = IntRect(IntVec2(x, y), IntVec2(x + 1, y + 1));
                continue;
            }

            changed.min.x = math::Min(changed.min.x, x);
            changed.max.x = math::Max(changed.max.x, x + 1);
            changed.max.y = y + 1;
        }
    }

    if (changed.IsEmpty()) {
        return WriteResult::Success(changed);
    }

    // 사각형 안에서도 달라지지 않은 정점은 layer의 지금 값을 다시 쓴다.
    const TerrainVertexRect vertices = LayerHeightsInclusive(changed);
    TerrainHeightGrid values;
    if (auto reset = values.Reset(changed); !reset) {
        return WriteResult::Failure(reset.Error());
    }

    if (auto read = edit.Data().ReadHeights(layerGuid_, vertices, values.heights.View()); !read) {
        return WriteResult::Failure(read.Error());
    }

    // 아래 layer들만 섞은 높이다. 맨 아래 layer면 높이 0이다.
    TerrainHeightGrid below;
    float scale = 1.0f;
    if (isCombined_) {
        if (auto reset = below.Reset(changed); !reset) {
            return WriteResult::Failure(reset.Error());
        }

        if (layerIndex_ > 0) {
            const Guid& belowGuid = edit.LayerAt(layerIndex_ - 1).state.layerGuid;
            if (auto read = edit.ReadCombinedHeights(belowGuid, vertices, below.heights.View(),
                                                     TerrainCombinedEnd::LayerResult);
                !read) {
                return WriteResult::Failure(read.Error());
            }
        }

        const float alpha = edit.LayerAt(layerIndex_).state.heightAlpha;
        scale = alpha != 0.0f ? 1.0f / alpha : 1.0f;
    }

    for (int32 y = changed.min.y; y < changed.max.y; ++y) {
        for (int32 x = changed.min.x; x < changed.max.x; ++x) {
            const usize index = grid_.IndexOf(x, y);
            const uint16 height = grid_.heights[index];
            if (height == original_[index]) {
                continue;
            }

            values.At(x, y) = isCombined_
                                  ? TerrainHeightCodec::FromLocalHeight(
                                        (TerrainHeightCodec::ToLocalHeight(height) -
                                         TerrainHeightCodec::ToLocalHeight(below.At(x, y))) *
                                        scale)
                                  : height;
        }
    }

    if (auto written = edit.Data().WriteHeights(layerGuid_, vertices, values.heights.View());
        !written) {
        return WriteResult::Failure(written.Error());
    }

    return WriteResult::Success(changed);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
