// 지형의 편집 선택(Docs/Design/Terrain 7.8.2절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/NumericLimits.h>
#include <Core/Algorithms.h>
#include <Core/Assert.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Platform/Fatal.h>
#include <Terrain/World/TerrainSelection.h>

namespace rocks {

namespace {

// 0쪽이 아니라 아래로 내리는 나눗셈이다(음수 정점의 타일).
int32 TerrainSelectionFloorDivide(int32 value, int32 divisor) noexcept {
    const int32 quotient = value / divisor;
    return value % divisor < 0 ? quotient - 1 : quotient;
}

bool TerrainSelectionHandleLess(ObjectHandle left, ObjectHandle right) noexcept {
    if (left.slot != right.slot) {
        return left.slot < right.slot;
    }

    return left.generation < right.generation;
}

bool TerrainSelectionTileLess(IntVec2 left, IntVec2 right) noexcept {
    return left.y != right.y ? left.y < right.y : left.x < right.x;
}

bool TerrainSelectionInRange(Span<const float> values) noexcept {
    for (const float value : values) {
        // NaN도 걸린다.
        if (!(value >= 0.0f && value <= 1.0f)) {
            return false;
        }
    }

    return true;
}

} // namespace

struct TerrainSelection::TilePart {
    // 타일 안 정점 범위다(양 끝 포함).
    IntVec2 localMin{};
    IntVec2 localMax{};
    // localMin이 가리키는 사각형 값의 자리와 사각형의 한 줄 길이다.
    usize first = 0;
    usize stride = 0;
};

TerrainSelection::TerrainSelection(Allocator& allocator) noexcept
    : allocator_(&allocator), components_(allocator), tiles_(allocator) {
}

void TerrainSelection::Reset(int32 componentSizeQuads) noexcept {
    if (componentSizeQuads < 1) {
        platform::Fatal("A terrain selection needs a positive component size");
    }

    quads_ = componentSizeQuads;
    components_.Clear();
    tiles_.Clear();
    ++revision_;
}

Result<void> TerrainSelection::SetComponents(Span<const ObjectHandle> components) noexcept {
    HashSet<ObjectHandle> next(*allocator_);
    if (auto reserved = next.Reserve(components.Size()); !reserved) {
        return reserved;
    }

    for (const ObjectHandle component : components) {
        if (component.IsNull()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (auto added = next.Add(component); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    bool same = next.Count() == components_.Count();
    next.ForEach([&](const ObjectHandle& component) noexcept {
        same = same && components_.Contains(component);
    });
    if (same) {
        return Result<void>::Success();
    }

    components_ = Move(next);
    ++revision_;
    return Result<void>::Success();
}

Result<void> TerrainSelection::AddComponents(Span<const ObjectHandle> components) noexcept {
    for (const ObjectHandle component : components) {
        if (component.IsNull()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    if (auto reserved = components_.Reserve(components_.Count() + components.Size()); !reserved) {
        return reserved;
    }

    const usize before = components_.Count();
    for (const ObjectHandle component : components) {
        if (auto added = components_.Add(component); !added) {
            platform::Fatal("A reserved terrain selection entry could not be added");
        }
    }

    if (components_.Count() != before) {
        ++revision_;
    }

    return Result<void>::Success();
}

void TerrainSelection::RemoveComponents(Span<const ObjectHandle> components) noexcept {
    bool removed = false;
    for (const ObjectHandle component : components) {
        removed = components_.Erase(component) || removed;
    }

    if (removed) {
        ++revision_;
    }
}

void TerrainSelection::ClearComponents() noexcept {
    if (!components_.IsEmpty()) {
        components_.Clear();
        ++revision_;
    }
}

Result<void> TerrainSelection::SelectedComponents(Array<ObjectHandle>& out) const noexcept {
    out.Clear();
    if (auto reserved = out.TryReserve(components_.Count()); !reserved) {
        return reserved;
    }

    components_.ForEach(
        [&](const ObjectHandle& component) noexcept { (void)out.TryPushBack(component); });
    algo::Sort(out.View(), &TerrainSelectionHandleLess);
    return Result<void>::Success();
}

uint64 TerrainSelection::PackKey(IntVec2 key) noexcept {
    return (static_cast<uint64>(static_cast<uint32>(key.x)) << 32) |
           static_cast<uint64>(static_cast<uint32>(key.y));
}

IntVec2 TerrainSelection::UnpackKey(uint64 packed) noexcept {
    return IntVec2(static_cast<int32>(static_cast<uint32>(packed >> 32)),
                   static_cast<int32>(static_cast<uint32>(packed)));
}

Result<usize> TerrainSelection::CheckRect(IntVec2 min, IntVec2 max) const noexcept {
    if (quads_ == 0) {
        return Result<usize>::Failure(ErrorCode::NotReady);
    }

    if (max.x < min.x || max.y < min.y) {
        return Result<usize>::Failure(ErrorCode::InvalidArgument);
    }

    const uint64 width = static_cast<uint64>(static_cast<int64>(max.x) - min.x + 1);
    const uint64 height = static_cast<uint64>(static_cast<int64>(max.y) - min.y + 1);
    if (width > NumericLimits<uint64>::Max() / height) {
        return Result<usize>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<usize>::Success(static_cast<usize>(width * height));
}

TerrainSelection::TilePart TerrainSelection::PartOf(IntVec2 key, IntVec2 min,
                                                    IntVec2 max) const noexcept {
    // 타일의 첫 정점이다. 끝 타일에서 int32를 넘지 않게 int64로 센다.
    const int64 baseX = static_cast<int64>(key.x) * quads_;
    const int64 baseY = static_cast<int64>(key.y) * quads_;
    const int64 fromX = math::Max<int64>(min.x - baseX, 0);
    const int64 fromY = math::Max<int64>(min.y - baseY, 0);

    TilePart part;
    part.localMin = IntVec2{static_cast<int32>(fromX), static_cast<int32>(fromY)};
    part.localMax = IntVec2{static_cast<int32>(math::Min<int64>(max.x - baseX, quads_ - 1)),
                            static_cast<int32>(math::Min<int64>(max.y - baseY, quads_ - 1))};
    part.stride = static_cast<usize>(static_cast<int64>(max.x) - min.x + 1);
    part.first = static_cast<usize>(baseY + fromY - min.y) * part.stride +
                 static_cast<usize>(baseX + fromX - min.x);
    return part;
}

Result<void> TerrainSelection::ReadRegion(IntVec2 min, IntVec2 max,
                                          Span<float> out) const noexcept {
    auto count = CheckRect(min, max);
    if (!count) {
        return Result<void>::Failure(count.Error());
    }

    if (count.Value() != out.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const int32 lastX = TerrainSelectionFloorDivide(max.x, quads_);
    const int32 lastY = TerrainSelectionFloorDivide(max.y, quads_);
    for (int32 tileY = TerrainSelectionFloorDivide(min.y, quads_); tileY <= lastY; ++tileY) {
        for (int32 tileX = TerrainSelectionFloorDivide(min.x, quads_); tileX <= lastX; ++tileX) {
            const IntVec2 key{tileX, tileY};
            const TilePart part = PartOf(key, min, max);
            const Tile* tile = tiles_.Find(PackKey(key));
            const bool hasValues = tile != nullptr && tile->nonZero != 0;
            for (int32 y = part.localMin.y; y <= part.localMax.y; ++y) {
                const usize row =
                    part.first + static_cast<usize>(y - part.localMin.y) * part.stride;
                for (int32 x = part.localMin.x; x <= part.localMax.x; ++x) {
                    const usize source =
                        static_cast<usize>(y) * static_cast<usize>(quads_) + static_cast<usize>(x);
                    out[row + static_cast<usize>(x - part.localMin.x)] =
                        hasValues ? tile->values[source] : 0.0f;
                }
            }
        }
    }

    return Result<void>::Success();
}

Result<void> TerrainSelection::WriteRegion(IntVec2 min, IntVec2 max,
                                           Span<const float> values) noexcept {
    auto count = CheckRect(min, max);
    if (!count) {
        return Result<void>::Failure(count.Error());
    }

    if (count.Value() != values.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!TerrainSelectionInRange(values)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const IntVec2 firstTile = TileAt(min);
    const IntVec2 lastTile = TileAt(max);

    // 값을 쓰기 전에 필요한 타일을 모두 만든다. 0만 쓰는 새 타일은 만들지 않는다.
    const usize tileValues = static_cast<usize>(quads_) * static_cast<usize>(quads_);
    for (int32 tileY = firstTile.y; tileY <= lastTile.y; ++tileY) {
        for (int32 tileX = firstTile.x; tileX <= lastTile.x; ++tileX) {
            const IntVec2 key{tileX, tileY};
            const TilePart part = PartOf(key, min, max);
            bool anyValue = false;
            for (int32 y = part.localMin.y; y <= part.localMax.y && !anyValue; ++y) {
                const usize row =
                    part.first + static_cast<usize>(y - part.localMin.y) * part.stride;
                const usize width = static_cast<usize>(part.localMax.x - part.localMin.x + 1);
                for (usize x = 0; x < width && !anyValue; ++x) {
                    anyValue = values[row + x] != 0.0f;
                }
            }

            if (!anyValue) {
                continue;
            }

            Tile* tile = tiles_.Find(PackKey(key));
            if (tile == nullptr) {
                auto added = tiles_.FindOrAdd(PackKey(key), Tile{Array<float>(*allocator_)});
                if (!added) {
                    ReleaseEmptyTiles();
                    return Result<void>::Failure(added.Error());
                }

                tile = tiles_.Find(PackKey(key));
            }

            if (tile->values.IsEmpty()) {
                if (auto sized = tile->values.TryResize(tileValues); !sized) {
                    ReleaseEmptyTiles();
                    return sized;
                }

                for (float& value : tile->values) {
                    value = 0.0f;
                }
            }
        }
    }

    bool changed = false;
    for (int32 tileY = firstTile.y; tileY <= lastTile.y; ++tileY) {
        for (int32 tileX = firstTile.x; tileX <= lastTile.x; ++tileX) {
            const IntVec2 key{tileX, tileY};
            Tile* tile = tiles_.Find(PackKey(key));
            if (tile == nullptr || tile->values.IsEmpty()) {
                continue;
            }

            const TilePart part = PartOf(key, min, max);
            bool tileChanged = false;
            for (int32 y = part.localMin.y; y <= part.localMax.y; ++y) {
                const usize row =
                    part.first + static_cast<usize>(y - part.localMin.y) * part.stride;
                for (int32 x = part.localMin.x; x <= part.localMax.x; ++x) {
                    float& current =
                        tile->values[static_cast<usize>(y) * static_cast<usize>(quads_) +
                                     static_cast<usize>(x)];
                    const float next = values[row + static_cast<usize>(x - part.localMin.x)];
                    if (current == next) {
                        continue;
                    }

                    tile->nonZero += next != 0.0f ? 1 : 0;
                    tile->nonZero -= current != 0.0f ? 1 : 0;
                    current = next;
                    tileChanged = true;
                }
            }

            if (tileChanged) {
                tile->revision = revision_ + 1;
                changed = true;
            }
        }
    }

    ReleaseEmptyTiles();
    if (changed) {
        ++revision_;
    }

    return Result<void>::Success();
}

void TerrainSelection::ReleaseEmptyTiles() noexcept {
    tiles_.ForEach([](const uint64&, Tile& tile) noexcept {
        if (tile.nonZero == 0) {
            tile.values.Empty();
        }
    });
}

void TerrainSelection::ClearRegion() noexcept {
    if (!HasAnyRegion()) {
        return;
    }

    ++revision_;
    tiles_.ForEach([&](const uint64&, Tile& tile) noexcept {
        if (tile.nonZero != 0) {
            tile.nonZero = 0;
            tile.values.Empty();
            tile.revision = revision_;
        }
    });
}

bool TerrainSelection::HasAnyRegion() const noexcept {
    bool any = false;
    tiles_.ForEach(
        [&](const uint64&, const Tile& tile) noexcept { any = any || tile.nonZero != 0; });
    return any;
}

IntVec2 TerrainSelection::TileAt(IntVec2 vertex) const noexcept {
    ROCKS_ASSERT(quads_ > 0);
    return IntVec2(TerrainSelectionFloorDivide(vertex.x, quads_),
                   TerrainSelectionFloorDivide(vertex.y, quads_));
}

Result<void> TerrainSelection::RegionTiles(Array<IntVec2>& out) const noexcept {
    out.Clear();
    if (auto reserved = out.TryReserve(tiles_.Count()); !reserved) {
        return reserved;
    }

    tiles_.ForEach([&](const uint64& packed, const Tile& tile) noexcept {
        if (tile.nonZero != 0) {
            (void)out.TryPushBack(UnpackKey(packed)); // 자리를 확보했다
        }
    });
    algo::Sort(out.View(), &TerrainSelectionTileLess);
    return Result<void>::Success();
}

Result<void> TerrainSelection::CopyTile(IntVec2 key, Array<float>& out) const noexcept {
    out.Clear();
    const Tile* tile = tiles_.Find(PackKey(key));
    return tile != nullptr && tile->nonZero != 0 ? out.TryAppend(tile->values.View())
                                                 : Result<void>::Success();
}

Result<void> TerrainSelection::SwapTile(IntVec2 key, Array<float>& values) noexcept {
    if (quads_ == 0) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const usize tileValues = static_cast<usize>(quads_) * static_cast<usize>(quads_);
    if ((!values.IsEmpty() && values.Size() != tileValues) ||
        !TerrainSelectionInRange(values.View())) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Tile* tile = tiles_.Find(PackKey(key));
    if (tile == nullptr) {
        if (values.IsEmpty()) {
            return Result<void>::Success();
        }

        auto added = tiles_.FindOrAdd(PackKey(key), Tile{Array<float>(*allocator_)});
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        tile = tiles_.Find(PackKey(key));
    }

    // 배열의 allocator가 다를 수 있으므로 내용을 옮긴다. 두 쪽의 자리를 먼저 확보한다.
    Array<float> next(*allocator_);
    if (auto copied = next.TryAppend(values.View()); !copied) {
        return copied;
    }

    if (auto reserved = values.TryReserve(tile->values.Size()); !reserved) {
        return reserved;
    }

    values.Clear();
    (void)values.TryAppend(tile->values.View()); // 자리를 확보했다
    tile->values = Move(next);
    tile->nonZero = 0;
    for (const float value : tile->values) {
        tile->nonZero += value != 0.0f ? 1 : 0;
    }

    if (tile->nonZero == 0) {
        tile->values.Empty();
    }

    tile->revision = ++revision_;
    return Result<void>::Success();
}

bool TerrainSelection::HasValues(IntVec2 key, IntVec2 localMax) const noexcept {
    const Tile* tile = tiles_.Find(PackKey(key));
    if (tile == nullptr || tile->nonZero == 0) {
        return false;
    }

    if (localMax.x == quads_ - 1 && localMax.y == quads_ - 1) {
        return true;
    }

    for (int32 y = 0; y <= localMax.y; ++y) {
        for (int32 x = 0; x <= localMax.x; ++x) {
            if (tile->values[static_cast<usize>(y) * static_cast<usize>(quads_) +
                             static_cast<usize>(x)] != 0.0f) {
                return true;
            }
        }
    }

    return false;
}

bool TerrainSelection::HasRegion(IntVec2 key) const noexcept {
    if (quads_ == 0) {
        return false;
    }

    // 자기 타일과, 오른쪽·아래·대각선 타일의 첫 줄이다.
    const int32 last = quads_ - 1;
    return HasValues(key, IntVec2{last, last}) ||
           HasValues(IntVec2{key.x + 1, key.y}, IntVec2{0, last}) ||
           HasValues(IntVec2{key.x, key.y + 1}, IntVec2{last, 0}) ||
           HasValues(IntVec2{key.x + 1, key.y + 1}, IntVec2{0, 0});
}

uint64 TerrainSelection::RegionRevision(IntVec2 key) const noexcept {
    const IntVec2 keys[] = {key, IntVec2{key.x + 1, key.y}, IntVec2{key.x, key.y + 1},
                            IntVec2{key.x + 1, key.y + 1}};
    uint64 latest = 0;
    for (const IntVec2 tileKey : keys) {
        if (const Tile* tile = tiles_.Find(PackKey(tileKey))) {
            latest = math::Max(latest, tile->revision);
        }
    }

    return latest;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
