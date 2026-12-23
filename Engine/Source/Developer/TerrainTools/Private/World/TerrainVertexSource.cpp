// 빈 칸의 값을 읽을 자리(Docs/Design/Terrain 8.9.8절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainVertexSource.h"

#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>

namespace rocks {

namespace {

constexpr int32 VertexSourceEmpty = -1;

// 줄 하나에서 칸마다 가장 가까운 채운 칸의 x다. 같으면 왼쪽이고, 없으면 VertexSourceEmpty다.
void VertexSourceFillRow(Span<const int32> owned, Span<int32> nearest) noexcept {
    const int32 count = static_cast<int32>(owned.Size());
    int32 last = VertexSourceEmpty;
    for (int32 x = 0; x < count; ++x) {
        const usize at = static_cast<usize>(x);
        last = owned[at] != VertexSourceEmpty ? x : last;
        nearest[at] = last;
    }

    last = VertexSourceEmpty;
    for (int32 x = count - 1; x >= 0; --x) {
        const usize at = static_cast<usize>(x);
        last = owned[at] != VertexSourceEmpty ? x : last;
        const int32 left = nearest[at];
        if (last != VertexSourceEmpty && (left == VertexSourceEmpty || last - x < x - left)) {
            nearest[at] = last;
        }
    }
}

} // namespace

Result<TerrainVertexSource> TerrainVertexSource::Create(int32 componentSizeQuads,
                                                        Span<const IntVec2> keys) noexcept {
    using SourceResult = Result<TerrainVertexSource>;
    if (componentSizeQuads < 1 || keys.IsEmpty()) {
        return SourceResult::Failure(ErrorCode::InvalidArgument);
    }

    TerrainVertexSource source;
    source.quads_ = componentSizeQuads;
    if (auto kept = source.keys_.TryAppend(keys); !kept) {
        return SourceResult::Failure(kept.Error());
    }

    IntVec2 low = keys[0];
    IntVec2 high = keys[0];
    for (const IntVec2& key : keys) {
        low = IntVec2(math::Min(low.x, key.x), math::Min(low.y, key.y));
        high = IntVec2(math::Max(high.x, key.x), math::Max(high.y, key.y));
    }

    source.minKey_ = low;
    source.cells_ = IntVec2(high.x - low.x + 1, high.y - low.y + 1);
    const usize count = static_cast<usize>(source.cells_.x) * static_cast<usize>(source.cells_.y);
    if (auto sized = source.nearest_.TryResize(count); !sized) {
        return SourceResult::Failure(sized.Error());
    }

    for (int32& cell : source.nearest_) {
        cell = VertexSourceEmpty;
    }

    for (usize index = 0; index < keys.Size(); ++index) {
        source.nearest_[source.CellAt(keys[index].x - low.x, keys[index].y - low.y)] =
            static_cast<int32>(index);
    }

    if (keys.Size() < count) {
        if (auto filled = source.FillMissing(); !filled) {
            return SourceResult::Failure(filled.Error());
        }
    }

    return SourceResult::Success(Move(source));
}

usize TerrainVertexSource::CellAt(int32 x, int32 y) const noexcept {
    return static_cast<usize>(y) * static_cast<usize>(cells_.x) + static_cast<usize>(x);
}

bool TerrainVertexSource::IsOwned(int32 x, int32 y) const noexcept {
    return keys_[static_cast<usize>(nearest_[CellAt(x, y)])] ==
           IntVec2(minKey_.x + x, minKey_.y + y);
}

Result<void> TerrainVertexSource::FillMissing() noexcept {
    const usize width = static_cast<usize>(cells_.x);
    Array<int32> rows(TerrainAllocator());
    if (auto sized = rows.TryResize(nearest_.Size()); !sized) {
        return sized;
    }

    for (int32 y = 0; y < cells_.y; ++y) {
        const usize first = CellAt(0, y);
        VertexSourceFillRow(Span<const int32>(nearest_.Data() + first, width),
                            Span<int32>(rows.Data() + first, width));
    }

    Array<int32> filled(TerrainAllocator());
    if (auto sized = filled.TryResize(nearest_.Size()); !sized) {
        return sized;
    }

    for (int32 y = 0; y < cells_.y; ++y) {
        for (int32 x = 0; x < cells_.x; ++x) {
            int64 best = 0;
            IntVec2 found(VertexSourceEmpty, VertexSourceEmpty);
            // 가까운 줄부터 본다. 줄까지의 거리만으로 이미 찾은 것보다 멀면 끝이다.
            const auto look = [&](int32 row, int64 rise) noexcept {
                const int32 column =
                    row < 0 || row >= cells_.y ? VertexSourceEmpty : rows[CellAt(x, row)];
                if (column == VertexSourceEmpty) {
                    return;
                }

                const int64 run = static_cast<int64>(column) - x;
                const int64 distance = run * run + rise * rise;
                const bool isFirst = found.y == VertexSourceEmpty;
                // 거리가 같으면 행 우선으로 앞선 칸이다.
                const bool isEarlier = row < found.y || (row == found.y && column < found.x);
                if (isFirst || distance < best || (distance == best && isEarlier)) {
                    best = distance;
                    found = IntVec2(column, row);
                }
            };

            for (int32 rise = 0; rise < cells_.y; ++rise) {
                const int64 reach = static_cast<int64>(rise) * rise;
                if (found.y != VertexSourceEmpty && reach > best) {
                    break;
                }

                look(y - rise, rise);
                look(y + rise, rise);
            }

            filled[CellAt(x, y)] = nearest_[CellAt(found.x, found.y)];
        }
    }

    nearest_ = Move(filled);
    return Result<void>::Success();
}

TerrainVertexPlace TerrainVertexSource::Find(IntVec2 vertex) const noexcept {
    const IntVec2 low = MinVertex();
    const IntVec2 high = MaxVertex();
    vertex = IntVec2(math::Clamp(vertex.x, low.x, high.x), math::Clamp(vertex.y, low.y, high.y));
    const IntVec2 local(vertex.x - low.x, vertex.y - low.y);
    // 마지막 정점은 마지막 칸의 것이다.
    IntVec2 cell(math::Min(local.x / quads_, cells_.x - 1),
                 math::Min(local.y / quads_, cells_.y - 1));
    if (!IsOwned(cell.x, cell.y)) {
        // 칸의 첫 줄에 있는 정점은 앞 칸도 갖는다. 마지막 정점은 마지막 칸의 끝 줄이라 아니다.
        const int32 left = local.x == cell.x * quads_ && cell.x > 0 ? cell.x - 1 : cell.x;
        const int32 above = local.y == cell.y * quads_ && cell.y > 0 ? cell.y - 1 : cell.y;
        if (IsOwned(left, above)) {
            cell = IntVec2(left, above);
        } else if (IsOwned(cell.x, above)) {
            cell.y = above;
        } else if (IsOwned(left, cell.y)) {
            cell.x = left;
        }
    }

    TerrainVertexPlace place;
    place.component = nearest_[CellAt(cell.x, cell.y)];
    const IntVec2 key = keys_[static_cast<usize>(place.component)];
    const int32 x = math::Clamp(vertex.x - key.x * quads_, 0, quads_);
    const int32 y = math::Clamp(vertex.y - key.y * quads_, 0, quads_);
    place.index = y * (quads_ + 1) + x;
    return place;
}

bool TerrainVertexSource::HasCell(IntVec2 key) const noexcept {
    const IntVec2 cell(key.x - minKey_.x, key.y - minKey_.y);
    return cell.x >= 0 && cell.x < cells_.x && cell.y >= 0 && cell.y < cells_.y &&
           IsOwned(cell.x, cell.y);
}

IntVec2 TerrainVertexSource::MinVertex() const noexcept {
    return IntVec2(minKey_.x * quads_, minKey_.y * quads_);
}

IntVec2 TerrainVertexSource::MaxVertex() const noexcept {
    return IntVec2((minKey_.x + cells_.x) * quads_, (minKey_.y + cells_.y) * quads_);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
