// 높이 그림에서 component가 없는 정점 채우기(Docs/Design/Terrain 8.9.8절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainHeightGaps.h"
#include "TerrainVertexPlace.h"

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <TerrainTools/Edit/TerrainEditData.h>
#include <TerrainTools/Edit/TerrainVertexRect.h>
#include <TerrainTools/World/TerrainWorldEdit.h>

namespace rocks {

TerrainHeightGaps::TerrainHeightGaps(TerrainVertexSource&& source, int32 quads) noexcept
    : source_(Move(source)), quads_(quads) {
}

Result<TerrainHeightGaps> TerrainHeightGaps::Create(const TerrainWorldEdit& edit) noexcept {
    using Created = Result<TerrainHeightGaps>;
    const usize count = edit.ComponentCount();
    Array<IntVec2> keys(TerrainAllocator());
    if (auto reserved = keys.TryReserve(count); !reserved) {
        return Created::Failure(reserved.Error());
    }

    for (usize index = 0; index < count; ++index) {
        (void)keys.TryPushBack(edit.ComponentKey(index)); // 자리를 확보했다
    }

    auto source = TerrainVertexSource::Create(edit.ComponentSizeQuads(), keys.View());
    if (!source) {
        return Created::Failure(source.Error());
    }

    TerrainHeightGaps gaps(Move(source.Value()), edit.ComponentSizeQuads());
    gaps.keys_ = Move(keys);
    if (auto sized = gaps.slots_.TryResize(count); !sized) {
        return Created::Failure(sized.Error());
    }

    for (int32& slot : gaps.slots_) {
        slot = NoSlot;
    }

    return Created::Success(Move(gaps));
}

Result<void> TerrainHeightGaps::Fill(const TerrainEditData& data, const Guid* layerGuid,
                                     const IntRect& vertices, TerrainHeightImage& image) noexcept {
    const usize width = static_cast<usize>(image.size.width);
    const auto indexOf = [&](int32 x, int32 y) noexcept {
        return static_cast<usize>(y - vertices.min.y) * width +
               static_cast<usize>(x - vertices.min.x);
    };
    ForgetOutside();
    const TerrainVertexRect rect{vertices.min, IntVec2(vertices.max.x - 1, vertices.max.y - 1)};
    const IntVec2 firstKey = TerrainWorldEdit::FirstKey(rect, quads_);
    const IntVec2 lastKey = TerrainWorldEdit::LastKey(rect, quads_);
    for (int32 cellY = firstKey.y; cellY <= lastKey.y; ++cellY) {
        for (int32 cellX = firstKey.x; cellX <= lastKey.x; ++cellX) {
            if (source_.HasCell(IntVec2(cellX, cellY))) {
                continue;
            }

            const int32 bottom = math::Min((cellY + 1) * quads_, rect.max.y);
            const int32 right = math::Min((cellX + 1) * quads_, rect.max.x);
            for (int32 y = math::Max(cellY * quads_, rect.min.y); y <= bottom; ++y) {
                for (int32 x = math::Max(cellX * quads_, rect.min.x); x <= right; ++x) {
                    const TerrainVertexPlace place = source_.Find(IntVec2(x, y));
                    const IntVec2 key = keys_[static_cast<usize>(place.component)];
                    // 이웃과 겹치는 정점은 자기 자리를 읽는다.
                    const IntVec2 from(key.x * quads_ + place.index % (quads_ + 1),
                                       key.y * quads_ + place.index / (quads_ + 1));
                    const bool isInside = from.x >= vertices.min.x && from.x < vertices.max.x &&
                                          from.y >= vertices.min.y && from.y < vertices.max.y;
                    if (isInside) {
                        image.values[indexOf(x, y)] = image.values[indexOf(from.x, from.y)];
                        continue;
                    }

                    const auto outside = ReadOutside(data, layerGuid, place);
                    if (!outside) {
                        return Result<void>::Failure(outside.Error());
                    }

                    image.values[indexOf(x, y)] = outside.Value();
                }
            }
        }
    }

    return Result<void>::Success();
}

Result<uint16> TerrainHeightGaps::ReadOutside(const TerrainEditData& data, const Guid* layerGuid,
                                              const TerrainVertexPlace& place) noexcept {
    int32& slot = slots_[static_cast<usize>(place.component)];
    const usize count = VerticesPerComponent();
    if (slot == NoSlot) {
        const usize first = outside_.Size();
        if (auto reserved = outsideComponents_.TryPushBack(place.component); !reserved) {
            return Result<uint16>::Failure(reserved.Error());
        }

        slot = static_cast<int32>(outsideComponents_.Size()) - 1;
        if (auto sized = outside_.TryResize(first + count); !sized) {
            return Result<uint16>::Failure(sized.Error());
        }

        const IntVec2 key = keys_[static_cast<usize>(place.component)];
        const TerrainVertexRect rect{IntVec2(key.x * quads_, key.y * quads_),
                                     IntVec2((key.x + 1) * quads_, (key.y + 1) * quads_)};
        const Span<uint16> values(outside_.Data() + first, count);
        const auto read = layerGuid != nullptr ? data.ReadHeights(*layerGuid, rect, values)
                                               : data.ReadMergedHeights(rect, values);
        if (!read) {
            return Result<uint16>::Failure(read.Error());
        }
    }

    return Result<uint16>::Success(
        outside_[static_cast<usize>(slot) * count + static_cast<usize>(place.index)]);
}

void TerrainHeightGaps::ForgetOutside() noexcept {
    for (const int32 component : outsideComponents_) {
        slots_[static_cast<usize>(component)] = NoSlot;
    }

    outsideComponents_.Clear();
    outside_.Clear();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
