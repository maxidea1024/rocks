// 칠하기 시작의 느린 증가(Docs/Design/Terrain 8.10.2절 — UE LandscapeEdModePaintTools.cpp:355–417).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainPaintStart.h"

#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>

namespace rocks {

namespace {

// 붓 값의 합이 이 수의 역수에 이르면 더 느려지지 않는다.
constexpr float PaintStartRate = 0.05f;
constexpr float PaintStartUnseen = -1.0f;

int32 PaintStartFloorDivide(int32 value, int32 divisor) noexcept {
    const int32 quotient = value / divisor;
    return value % divisor < 0 ? quotient - 1 : quotient;
}

} // namespace

IntVec2 TerrainPaintStart::TileOf(IntVec2 vertex) noexcept {
    return IntVec2(PaintStartFloorDivide(vertex.x, TileSide),
                   PaintStartFloorDivide(vertex.y, TileSide));
}

TerrainPaintStart::Tile* TerrainPaintStart::FindTile(IntVec2 key) noexcept {
    if (last_ < tiles_.Size() && tiles_[last_].key == key) {
        return &tiles_[last_];
    }

    for (usize index = 0; index < tiles_.Size(); ++index) {
        if (tiles_[index].key == key) {
            last_ = index;
            return &tiles_[index];
        }
    }

    return nullptr;
}

Result<void> TerrainPaintStart::Cover(const IntRect& rect) noexcept {
    if (rect.IsEmpty()) {
        return Result<void>::Success();
    }

    constexpr usize Count = static_cast<usize>(TileSide) * static_cast<usize>(TileSide);
    const IntVec2 first = TileOf(rect.min);
    const IntVec2 last = TileOf(IntVec2(rect.max.x - 1, rect.max.y - 1));
    for (int32 y = first.y; y <= last.y; ++y) {
        for (int32 x = first.x; x <= last.x; ++x) {
            if (FindTile(IntVec2(x, y)) != nullptr) {
                continue;
            }

            Tile tile;
            tile.key = IntVec2(x, y);
            if (auto resized = tile.original.TryResize(Count); !resized) {
                return resized;
            }

            if (auto resized = tile.influence.TryResize(Count); !resized) {
                return resized;
            }

            for (float& value : tile.influence) {
                value = PaintStartUnseen;
            }

            if (auto added = tiles_.TryPushBack(Move(tile)); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

uint8 TerrainPaintStart::Visit(IntVec2 vertex, uint8 current, float brush) noexcept {
    const IntVec2 key = TileOf(vertex);
    Tile* tile = FindTile(key);
    ROCKS_ASSERT(tile != nullptr);
    const usize index = static_cast<usize>(vertex.y - key.y * TileSide) * TileSide +
                        static_cast<usize>(vertex.x - key.x * TileSide);
    float& influence = tile->influence[index];
    if (influence < 0.0f) {
        influence = 0.0f;
        tile->original[index] = current;
    }

    const float original = static_cast<float>(tile->original[index]);
    const float amount = math::Min(influence * PaintStartRate, 1.0f);
    influence += brush;
    return static_cast<uint8>(original + amount * (static_cast<float>(current) - original));
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
