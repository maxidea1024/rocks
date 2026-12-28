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

constexpr uint8 NumberAt(uint32 vertex) noexcept {
    return static_cast<uint8>((vertex * 5) % 17);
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

// 장 수는 weight의 장, 물리 머티리얼 번호의 장, 높이의 장으로 정한다.
TEST(Renderer_TerrainGrassMapLayers) {
    CHECK(render::TerrainGrassMapLayerCount(0, false) == 1);
    CHECK(render::TerrainGrassMapLayerCount(0, true) == 2);
    CHECK(render::TerrainGrassMapLayerCount(2, true) == 2);
    CHECK(render::TerrainGrassMapLayerCount(3, false) == 2);
    CHECK(render::TerrainGrassMapLayerCount(6, true) == 3);
    CHECK(render::TerrainGrassMapLayerCount(7, true) == 4);
    CHECK(render::TerrainGrassMapLayerCount(render::TerrainGrassMapMaxWeights, true) == 10);
}

TEST(Renderer_TerrainGrassMapDecodesEveryLayout) {
    SystemAllocator allocator;
    constexpr uint32 Counts[] = {0, 1, 2, 3, 6, 7, render::TerrainGrassMapMaxWeights};
    constexpr usize CountCount = sizeof(Counts) / sizeof(Counts[0]);
    // 앞의 반은 번호 장이 없고 뒤의 반은 있다.
    for (usize step = 0; step < CountCount * 2; ++step) {
        const uint32 count = Counts[step % CountCount];
        const bool hasNumbers = step >= CountCount;
        const uint32 layers = render::TerrainGrassMapLayerCount(count, hasNumbers);
        const uint32 weightLayers = count == 0 ? 1u : PlaceOf(count - 1).layer + 1;
        CHECK(layers == weightLayers + (hasNumbers ? 1u : 0u));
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

            if (hasNumbers) {
                texel(layers - 1, vertex)[0] = NumberAt(vertex);
            }
        }

        const render::TerrainGrassMapLayout layout{Verts, count, hasNumbers};
        Array<uint16> heights(allocator);
        Array<uint8> weights(allocator);
        Array<uint8> numbers(allocator);
        REQUIRE(render::DecodeTerrainGrassMap(pixels.View(), layout, heights, weights, numbers));
        REQUIRE(heights.Size() == VertexCount && weights.Size() == usize{VertexCount} * count);
        REQUIRE(numbers.Size() == (hasNumbers ? VertexCount : 0u));
        uint32 wrong = 0;
        for (uint32 vertex = 0; vertex < VertexCount; ++vertex) {
            wrong += heights[vertex] == HeightAt(vertex) ? 0u : 1u;
            wrong += !hasNumbers || numbers[vertex] == NumberAt(vertex) ? 0u : 1u;
            for (uint32 plane = 0; plane < count; ++plane) {
                wrong += weights[usize{plane} * VertexCount + vertex] == WeightAt(plane, vertex)
                             ? 0u
                             : 1u;
            }
        }

        CHECK(wrong == 0);
        // 한 texel이라도 모자라거나 남으면 받지 않고 배열을 비운다.
        CHECK(render::DecodeTerrainGrassMap(Span<const uint8>(pixels.Data(), pixels.Size() - 4),
                                            layout, heights, weights, numbers)
                  .Error() == ErrorCode::CorruptData);
        CHECK(heights.IsEmpty() && weights.IsEmpty() && numbers.IsEmpty());
        // 번호 장이 있는지를 다르게 알면 크기가 맞지 않는다.
        CHECK(render::DecodeTerrainGrassMap(pixels.View(), {Verts, count, !hasNumbers}, heights,
                                            weights, numbers)
                  .Error() == ErrorCode::CorruptData);
    }

    Array<uint16> heights(allocator);
    Array<uint8> weights(allocator);
    Array<uint8> numbers(allocator);
    CHECK(render::DecodeTerrainGrassMap({}, {Verts, render::TerrainGrassMapMaxWeights + 1, false},
                                        heights, weights, numbers)
              .Error() == ErrorCode::InvalidArgument);
}

} // namespace rocks::test
