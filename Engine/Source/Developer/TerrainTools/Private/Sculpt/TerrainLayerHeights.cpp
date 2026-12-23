// edit layer 높이의 격자 읽기와 쓰기(Docs/Design/Terrain 8.9.2절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/TerrainHeightCodec.h>
#include <TerrainTools/Edit/TerrainEditData.h>
#include <TerrainTools/Edit/TerrainMissingHeights.h>
#include <TerrainTools/Sculpt/TerrainLayerHeights.h>
#include <TerrainTools/World/TerrainWorldEdit.h>

namespace rocks {

namespace {

// 이 layer까지 섞은 높이나 layer의 값을 읽는다.
Result<TerrainEditAccess> LayerHeightsRead(const TerrainWorldEdit& edit, const Guid& layerGuid,
                                           bool isCombined, const TerrainVertexRect& rect,
                                           Span<uint16> out) noexcept {
    return isCombined ? edit.Data().ReadCombinedHeights(layerGuid, rect, out)
                      : edit.Data().ReadHeights(layerGuid, rect, out);
}

// component가 없는 칸 하나를 이웃에서 채운다.
class LayerHeightsFill {
public:
    LayerHeightsFill(const TerrainWorldEdit& edit, const Guid& layerGuid, bool isCombined) noexcept
        : edit_(edit), layerGuid_(layerGuid), isCombined_(isCombined),
          quads_(edit.ComponentSizeQuads()) {
    }

    // 이웃이 하나도 없으면 grid를 그대로 둔다.
    Result<void> Run(IntVec2 key, TerrainHeightGrid& grid) noexcept {
        const usize verts = static_cast<usize>(quads_) + 1;
        const IntVec2 low(key.x * quads_, key.y * quads_);
        const IntVec2 high(low.x + quads_, low.y + quads_);
        TerrainMissingHeights missing;
        const Side sides[] = {
            {IntVec2(-1, 0), {low, IntVec2(low.x, high.y)}, &missing.left},
            {IntVec2(1, 0), {IntVec2(high.x, low.y), high}, &missing.right},
            {IntVec2(0, -1), {low, IntVec2(high.x, low.y)}, &missing.top},
            {IntVec2(0, 1), {IntVec2(low.x, high.y), high}, &missing.bottom},
        };
        bool hasNeighbor = false;
        for (usize index = 0; index < SideCount; ++index) {
            const Side& side = sides[index];
            if (!edit_.HasComponent(key + side.offset)) {
                continue;
            }

            Array<uint16>& line = lines_[index];
            if (auto resized = line.TryResize(verts); !resized) {
                return resized;
            }

            if (auto read =
                    LayerHeightsRead(edit_, layerGuid_, isCombined_, side.vertices, line.View());
                !read) {
                return Result<void>::Failure(read.Error());
            }

            *side.target = line.View();
            hasNeighbor = true;
        }

        const IntVec2 offsets[] = {IntVec2(-1, -1), IntVec2(1, -1), IntVec2(-1, 1), IntVec2(1, 1)};
        for (usize index = 0; index < TerrainMissingHeights::CornerCount; ++index) {
            const IntVec2 offset = offsets[index];
            if (!edit_.HasComponent(key + offset)) {
                continue;
            }

            const IntVec2 vertex(offset.x < 0 ? low.x : high.x, offset.y < 0 ? low.y : high.y);
            uint16 value = 0;
            if (auto read = LayerHeightsRead(edit_, layerGuid_, isCombined_, {vertex, vertex},
                                             Span<uint16>(&value, 1));
                !read) {
                return Result<void>::Failure(read.Error());
            }

            missing.corners[index] = value;
            hasNeighbor = true;
        }

        return hasNeighbor ? Copy(missing, low, grid) : Result<void>::Success();
    }

private:
    static constexpr usize SideCount = 4;

    struct Side {
        IntVec2 offset;
        TerrainVertexRect vertices;
        Span<const uint16>* target;
    };

    Result<void> Copy(const TerrainMissingHeights& missing, IntVec2 low,
                      TerrainHeightGrid& grid) noexcept {
        const int32 verts = quads_ + 1;
        if (auto resized = tile_.TryResize(static_cast<usize>(verts) * static_cast<usize>(verts));
            !resized) {
            return resized;
        }

        if (auto filled = missing.Fill(quads_, tile_.View()); !filled) {
            return filled;
        }

        const int32 minX = math::Max(low.x, grid.bounds.min.x);
        const int32 minY = math::Max(low.y, grid.bounds.min.y);
        const int32 maxX = math::Min(low.x + verts, grid.bounds.max.x);
        const int32 maxY = math::Min(low.y + verts, grid.bounds.max.y);
        for (int32 y = minY; y < maxY; ++y) {
            for (int32 x = minX; x < maxX; ++x) {
                const usize index = static_cast<usize>(y - low.y) * static_cast<usize>(verts) +
                                    static_cast<usize>(x - low.x);
                grid.At(x, y) = tile_[index];
            }
        }

        return Result<void>::Success();
    }

    const TerrainWorldEdit& edit_;
    const Guid& layerGuid_;
    bool isCombined_ = false;
    int32 quads_ = 0;
    Array<uint16> lines_[SideCount] = {
        Array<uint16>(TerrainAllocator()), Array<uint16>(TerrainAllocator()),
        Array<uint16>(TerrainAllocator()), Array<uint16>(TerrainAllocator())};
    Array<uint16> tile_{TerrainAllocator()};
};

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

    if (auto reset = out.grid_.Reset(rect); !reset) {
        return ReadResult::Failure(reset.Error());
    }

    const TerrainVertexRect vertices = LayerHeightsInclusive(rect);
    auto read = LayerHeightsRead(edit, layerGuid, isCombined, vertices, out.grid_.heights.View());
    if (!read) {
        return ReadResult::Failure(read.Error());
    }

    out.hasGaps_ = read.Value().skippedVertices > 0;
    if (out.hasGaps_) {
        // 빈 칸을 먼저 채우고, 이웃과 겹치는 줄이 이웃의 값이 되게 한 번 더 읽는다.
        const int32 quads = edit.ComponentSizeQuads();
        const IntVec2 first = TerrainWorldEdit::FirstKey(vertices, quads);
        const IntVec2 last = TerrainWorldEdit::LastKey(vertices, quads);
        LayerHeightsFill fill(edit, layerGuid, isCombined);
        for (int32 y = first.y; y <= last.y; ++y) {
            for (int32 x = first.x; x <= last.x; ++x) {
                if (edit.HasComponent(IntVec2(x, y))) {
                    continue;
                }

                if (auto filled = fill.Run(IntVec2(x, y), out.grid_); !filled) {
                    return ReadResult::Failure(filled.Error());
                }
            }
        }

        read = LayerHeightsRead(edit, layerGuid, isCombined, vertices, out.grid_.heights.View());
        if (!read) {
            return ReadResult::Failure(read.Error());
        }
    }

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
            if (auto read =
                    edit.Data().ReadCombinedHeights(belowGuid, vertices, below.heights.View());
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
