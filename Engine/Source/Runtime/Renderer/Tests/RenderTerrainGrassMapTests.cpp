#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <RenderData/EditorPicking.h>
#include <RenderData/RenderTerrainGrassMap.h>
#include <TestSupport/Test.h>

// grass map 결과의 형식 시험이다(Docs/Design/Renderer 55.7절 TNR10).
namespace rocks::test {

namespace render_terrain_grass_map_tests_file {

constexpr uint32 Verts = 3;
constexpr uint32 VertexCount = Verts * Verts;

// 시험이 정한 정점의 높이와 weight다.
constexpr uint16 HeightAt(uint32 vertex) noexcept {
    return static_cast<uint16>(0x1234 + vertex * 0x101);
}

constexpr uint8 WeightAt(uint32 plane, uint32 vertex) noexcept {
    return static_cast<uint8>(plane * 7 + vertex + 1);
}

// weight plane이 놓인 장과 channel이다(TerrainGrassPass.rsf와 같은 배치를 따로 적었다).
struct Place {
    uint32 layer = 0;
    uint32 channel = 0;
};

constexpr Place PlaceOf(uint32 plane) noexcept {
    if (plane < 2) {
        return Place{0, 3 - plane};
    }

    return Place{1 + (plane - 2) / 4, (plane - 2) % 4};
}

} // namespace render_terrain_grass_map_tests_file

using namespace render_terrain_grass_map_tests_file;

TEST(Renderer_TerrainGrassMapTagRoundTrip) {
    for (const ErrorCode error :
         {ErrorCode::None, ErrorCode::NotReady, ErrorCode::DependencyFailed}) {
        render::TerrainGrassMapTag tag;
        REQUIRE(render::DecodeTerrainGrassMapTag(
            render::EncodeTerrainGrassMapTag({0xfedcba98u, error}), tag));
        CHECK(tag.request == 0xfedcba98u && tag.error == error);
    }

    // 다른 readback의 tag는 받지 않고 out도 그대로다.
    render::TerrainGrassMapTag tag{7, ErrorCode::NotFound};
    CHECK(!render::DecodeTerrainGrassMapTag(0, tag));
    CHECK(!render::DecodeTerrainGrassMapTag(render::EditorPickReadbackTag, tag));
    CHECK(tag.request == 7 && tag.error == ErrorCode::NotFound);
}

TEST(Renderer_TerrainGrassMapDecodesEveryLayout) {
    SystemAllocator allocator;
    for (const uint32 count : {1u, 2u, 3u, 6u, 7u, render::TerrainGrassMapMaxWeights}) {
        const uint32 layers = render::TerrainGrassMapLayerCount(count);
        CHECK(layers == PlaceOf(count - 1).layer + 1);
        // 정점마다 texel 하나인 정사각형을 옆으로 이은 그림이다.
        Array<uint8> pixels(allocator);
        REQUIRE(pixels.TryResize(usize{VertexCount} * layers * 4));
        const auto texel = [&](uint32 layer, uint32 vertex) noexcept {
            const usize x = usize{layer} * Verts + vertex % Verts;
            return &pixels[((vertex / Verts) * usize{Verts} * layers + x) * 4];
        };
        for (uint32 vertex = 0; vertex < VertexCount; ++vertex) {
            texel(0, vertex)[0] = static_cast<uint8>(HeightAt(vertex) >> 8);
            texel(0, vertex)[1] = static_cast<uint8>(HeightAt(vertex) & 0xff);
            for (uint32 plane = 0; plane < count; ++plane) {
                const Place place = PlaceOf(plane);
                texel(place.layer, vertex)[place.channel] = WeightAt(plane, vertex);
            }
        }

        Array<uint16> heights(allocator);
        Array<uint8> weights(allocator);
        REQUIRE(render::DecodeTerrainGrassMap(pixels.View(), Verts, count, heights, weights));
        REQUIRE(heights.Size() == VertexCount && weights.Size() == usize{VertexCount} * count);
        uint32 wrong = 0;
        for (uint32 vertex = 0; vertex < VertexCount; ++vertex) {
            wrong += heights[vertex] == HeightAt(vertex) ? 0u : 1u;
            for (uint32 plane = 0; plane < count; ++plane) {
                wrong += weights[usize{plane} * VertexCount + vertex] == WeightAt(plane, vertex)
                             ? 0u
                             : 1u;
            }
        }

        CHECK(wrong == 0);
        // 한 texel이라도 모자라거나 남으면 받지 않고 배열을 비운다.
        CHECK(render::DecodeTerrainGrassMap(Span<const uint8>(pixels.Data(), pixels.Size() - 4),
                                            Verts, count, heights, weights)
                  .Error() == ErrorCode::CorruptData);
        CHECK(heights.IsEmpty() && weights.IsEmpty());
    }

    Array<uint16> heights(allocator);
    Array<uint8> weights(allocator);
    CHECK(render::DecodeTerrainGrassMap({}, Verts, 0, heights, weights).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(render::DecodeTerrainGrassMap({}, Verts, render::TerrainGrassMapMaxWeights + 1, heights,
                                        weights)
              .Error() == ErrorCode::InvalidArgument);
}

} // namespace rocks::test
