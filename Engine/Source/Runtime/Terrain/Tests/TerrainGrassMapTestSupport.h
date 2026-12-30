#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <Core/Text/StringView.h>
#include <Terrain/Grass/TerrainGrassMap.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/TerrainHeightCodec.h>

// 손으로 만드는 grass map이다(Docs/Design/Terrain 6.8.7절 1·2). map과 배치 시험이 함께 쓴다.
namespace rocks::test::terrain_grass_map {

inline NameKey GrassKey(StringView name) noexcept {
    auto key = TryMakeNameKey(name);
    return key ? key.Value() : NameKey{};
}

// map 하나를 만드는 입력이다. 처음에는 높이 0이고 평면도 구멍도 없다.
struct GrassMapInput {
    explicit GrassMapInput(int32 componentQuads) noexcept : quads(componentQuads) {
        ok = heights.TryResize(VertexCount()).IsOk();
        for (uint16& height : heights) {
            height = TerrainHeightCodec::DefaultHeight;
        }
    }

    usize VertexCount() const noexcept {
        const usize side = static_cast<usize>(quads) + 1;
        return side * side;
    }

    usize Vertex(int32 x, int32 y) const noexcept {
        return static_cast<usize>(y) * (static_cast<usize>(quads) + 1) + static_cast<usize>(x);
    }

    // 모든 정점이 weight인 평면을 더한다.
    bool Add(StringView name, uint8 weight) noexcept {
        TerrainGrassPlane plane;
        if (!plane.name.TryAssign(name) || !plane.weights.TryResize(VertexCount())) {
            return false;
        }

        for (uint8& value : plane.weights) {
            value = weight;
        }

        return planes.TryPushBack(Move(plane)).IsOk();
    }

    // 정점을 구멍으로 칠한다.
    bool Hole(int32 x, int32 y, uint8 weight = 255) noexcept {
        if (holes.IsEmpty() && !holes.TryResize(VertexCount())) {
            return false;
        }

        holes[Vertex(x, y)] = weight;
        return true;
    }

    // height(x, y)(정점 번호 → 로컬 cm)로 높이를 채운다.
    template <class Function>
    void SetHeights(const Function& height) noexcept {
        for (int32 y = 0; y <= quads; ++y) {
            for (int32 x = 0; x <= quads; ++x) {
                heights[Vertex(x, y)] = TerrainHeightCodec::FromLocalHeight(height(x, y));
            }
        }
    }

    // 입력을 옮겨 담아 만든다. 한 번만 부른다.
    Result<SharedPtr<const TerrainGrassMap>> Make() noexcept {
        return TerrainGrassMap::TryCreate(quads, Move(heights), Move(planes), holes.View());
    }

    int32 quads = 0;
    bool ok = false;
    Array<uint16> heights{TerrainAllocator()};
    Array<TerrainGrassPlane> planes{TerrainAllocator()};
    Array<uint8> holes{TerrainAllocator()};
};

} // namespace rocks::test::terrain_grass_map
