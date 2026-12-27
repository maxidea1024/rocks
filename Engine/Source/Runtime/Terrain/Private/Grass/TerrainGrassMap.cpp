// component의 grass map(Docs/Design/Terrain 6.8.2절).
#include <Core/Algorithms.h>
#include <Core/Move.h>
#include <Terrain/Grass/TerrainGrassMap.h>
#include <Terrain/Layers/TerrainHoleWeight.h>
#include <Terrain/TerrainSizing.h>

namespace rocks {

namespace {

using GrassMapResult = Result<SharedPtr<const TerrainGrassMap>>;

bool IsZeroGrassPlane(Span<const uint8> weights) noexcept {
    for (const uint8 weight : weights) {
        if (weight != 0) {
            return false;
        }
    }

    return true;
}

// 구멍 weight(정점마다)를 칸마다의 bit로 바꾼다. 구멍이 하나도 없으면 holes를 비워 둔다.
Result<void> FillGrassHoles(int32 quads, Span<const uint8> weights, Array<uint8>& holes) noexcept {
    const usize side = static_cast<usize>(quads);
    if (auto sized = holes.TryResize(TerrainGrassMap::HoleByteCount(quads)); !sized) {
        return sized;
    }

    bool any = false;
    for (usize y = 0; y < side; ++y) {
        for (usize x = 0; x < side; ++x) {
            if (weights[y * (side + 1) + x] > TerrainHoleWeightThreshold) {
                const usize bit = y * side + x;
                holes[bit / 8] = static_cast<uint8>(holes[bit / 8] | (1u << (bit % 8)));
                any = true;
            }
        }
    }

    if (!any) {
        holes = Array<uint8>(TerrainAllocator());
    }

    return Result<void>::Success();
}

} // namespace

GrassMapResult TerrainGrassMap::TryCreate(int32 componentSizeQuads, Array<uint16>&& heights,
                                          Array<TerrainGrassPlane>&& planes,
                                          Span<const uint8> holeWeights) noexcept {
    if (!TerrainSizing::IsValidComponentSizeQuads(componentSizeQuads)) {
        return GrassMapResult::Failure(ErrorCode::InvalidArgument);
    }

    const usize side = static_cast<usize>(componentSizeQuads) + 1;
    const usize vertices = side * side;
    if (heights.Size() != vertices || (holeWeights.Size() != 0 && holeWeights.Size() != vertices)) {
        return GrassMapResult::Failure(ErrorCode::InvalidArgument);
    }

    for (TerrainGrassPlane& plane : planes) {
        const StringView name = plane.name.View();
        auto key = TryMakeNameKey(name);
        if (!key || key.Value().IsNone() || name.ByteCount() > MaxNameBytes ||
            plane.weights.Size() != vertices) {
            return GrassMapResult::Failure(ErrorCode::InvalidArgument);
        }

        plane.key = key.Value();
    }

    algo::Sort(planes.View(),
               [](const TerrainGrassPlane& left, const TerrainGrassPlane& right) noexcept {
                   return TerrainGrassKeyLess(left.key, right.key);
               });
    for (usize index = 1; index < planes.Size(); ++index) {
        if (planes[index - 1].key == planes[index].key) {
            return GrassMapResult::Failure(ErrorCode::AlreadyExists);
        }
    }

    auto created = SharedPtr<TerrainGrassMap>::TryMake(TerrainAllocator());
    if (!created) {
        return GrassMapResult::Failure(created.Error());
    }

    TerrainGrassMap& map = *created.Value();
    map.componentSizeQuads_ = componentSizeQuads;
    for (TerrainGrassPlane& plane : planes) {
        if (IsZeroGrassPlane(plane.weights.View())) {
            continue;
        }

        if (auto pushed = map.planes_.TryPushBack(Move(plane)); !pushed) {
            return GrassMapResult::Failure(pushed.Error());
        }
    }

    if (!map.planes_.IsEmpty()) {
        map.heights_ = Move(heights);
        if (holeWeights.Size() != 0) {
            if (auto filled = FillGrassHoles(componentSizeQuads, holeWeights, map.holes_);
                !filled) {
                return GrassMapResult::Failure(filled.Error());
            }
        }
    }

    return GrassMapResult::Success(SharedPtr<const TerrainGrassMap>(Move(created.Value())));
}

GrassMapResult TerrainGrassMap::TryCreateEmpty(int32 componentSizeQuads) noexcept {
    if (!TerrainSizing::IsValidComponentSizeQuads(componentSizeQuads)) {
        return GrassMapResult::Failure(ErrorCode::InvalidArgument);
    }

    auto created = SharedPtr<TerrainGrassMap>::TryMake(TerrainAllocator());
    if (!created) {
        return GrassMapResult::Failure(created.Error());
    }

    created.Value()->componentSizeQuads_ = componentSizeQuads;
    return GrassMapResult::Success(SharedPtr<const TerrainGrassMap>(Move(created.Value())));
}

const TerrainGrassPlane* TerrainGrassMap::FindPlane(NameKey key) const noexcept {
    // 한 component의 grass 이름은 몇 개뿐이라 차례로 본다.
    for (const TerrainGrassPlane& plane : planes_) {
        if (plane.key == key) {
            return &plane;
        }
    }

    return nullptr;
}

bool TerrainGrassMap::IsHole(int32 quadX, int32 quadY) const noexcept {
    if (holes_.IsEmpty() || quadX < 0 || quadY < 0 || quadX >= componentSizeQuads_ ||
        quadY >= componentSizeQuads_) {
        return false;
    }

    const usize bit = static_cast<usize>(quadY) * static_cast<usize>(componentSizeQuads_) +
                      static_cast<usize>(quadX);
    return (holes_[bit / 8] & (1u << (bit % 8))) != 0;
}

usize TerrainGrassMap::MemoryBytes() const noexcept {
    usize bytes = heights_.Size() * sizeof(uint16) + holes_.Size();
    for (const TerrainGrassPlane& plane : planes_) {
        bytes += plane.weights.Size() + plane.name.View().ByteCount();
    }

    return bytes;
}

} // namespace rocks
