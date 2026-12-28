#include "../../RenderGraph/Tests/GraphTestSupport.h"
#include "../Private/RecordedTextureImport.h"

#include <Base/InitializerList.h>
#include <Graphics/Device.h>
#include <GraphicsTypes/PixelFormat.h>
#include <GraphicsTypes/TextureDimension.h>
#include <Renderer/SkyLightGpu.h>
#include <TestSupport/Test.h>

// 게임 lane이 mip 수를 적어 보낸 텍스처를 들이는 시험이다(Docs/Design/TextureStreaming 5.7.3절).
using namespace rocks;
namespace recorded_texture_import_tests_file {

namespace {

using render::testing::GraphBench;

render::RenderTextureRef Bound(GraphBench& bench, graphics::TextureDimension dimension,
                               uint32 mips) noexcept {
    graphics::TextureDesc desc;
    desc.dimension = dimension;
    desc.width = 8;
    desc.height = 8;
    desc.mipLevels = mips;
    desc.format = graphics::PixelFormat::RGBA8Unorm;
    auto created = bench.device.CreateTexture(desc, {});
    auto reserved = bench.handles.Reserve(render::RenderResourceKind::Texture);
    if (!created || !reserved || !bench.handles.BindTexture(reserved.Value(), created.Value())) {
        return render::RenderTextureRef{};
    }

    return render::RenderTextureRef{reserved.Value().slot};
}

} // namespace

// 적은 뒤에 장치의 mip이 늘거나 줄어도 들인다. 실패하면 그래프 전체가 그려지지 않는다.
TEST(RecordedTextureImport_FollowsTheDeviceMips) {
    for (const uint32 recorded : {0u, 2u, 3u, 4u}) {
        GraphBench bench;
        render::RenderGraph graph(bench.Next());
        const render::RenderTextureRef flat =
            Bound(bench, graphics::TextureDimension::Texture2D, 3);
        const render::RenderTextureRef cube =
            Bound(bench, graphics::TextureDimension::TextureCube, 3);
        REQUIRE(!flat.IsNull() && !cube.IsNull());
        auto source = render::ImportRecordedTexture(graph, flat, recorded, 1, "Source");
        REQUIRE(source);
        CHECK(graph.MipLevels(source.Value()) == 3);

        // 지정 cubemap은 mip이 없다고 온 것과 면이 여섯이 아닌 것만 거절하고, 그래프는 살려 둔다.
        auto sky = render::ImportSkyLightSpecifiedCubemap(bench.device, bench.handles, graph, cube,
                                                          recorded);
        CHECK(sky.IsOk() == (recorded != 0));
        CHECK(!sky || graph.MipLevels(sky.Value()) == 3);
        CHECK(!render::ImportSkyLightSpecifiedCubemap(bench.device, bench.handles, graph, flat, 3));
        CHECK(graph.Execute());
    }
}

// 밉을 고르는 계산에 넘길 크기는 장치의 맨 위 mip이다.
TEST(RecordedTextureImport_SizesFollowTheDeviceMips) {
    render::RenderProfileTexture recorded;
    recorded.width = 64;
    recorded.height = 2;
    recorded.mips = 7;
    const auto matches = [&](uint32 mips, uint32 width, uint32 height, uint32 expected) noexcept {
        const render::RenderProfileTexture texture = render::WithDeviceMips(recorded, mips);
        return texture.width == width && texture.height == height && texture.mips == expected &&
               texture.texture == recorded.texture;
    };
    CHECK(matches(7, 64, 2, 7));
    CHECK(matches(9, 256, 8, 9));
    CHECK(matches(5, 16, 1, 5));
    CHECK(matches(0, 64, 2, 7));
    recorded.mips = 0;
    CHECK(matches(5, 64, 2, 0));
}

} // namespace recorded_texture_import_tests_file
