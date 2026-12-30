#include "GraphTestSupport.h"

#include <TestSupport/Test.h>

// 렌더 handle이 없는 장치 텍스처의 import 시험이다(Docs/Design/RenderBase 7.4절).
using namespace rocks;
namespace render_graph_device_import_tests_file {

using namespace rocks::render;
using namespace rocks::render::testing;
using graphics::ResourceAccess;

namespace {

TraceScopeName DeviceImportPassName("Graph.DeviceImport");

graphics::TextureHandle CreateBorrowed(GraphBench& bench) noexcept {
    graphics::TextureDesc desc;
    desc.width = 4;
    desc.height = 4;
    desc.usage = graphics::TextureUsage::RenderTarget;
    auto created = bench.device.CreateTexture(desc, {});
    return created ? created.Value() : graphics::TextureHandle{};
}

} // namespace

// 쓰는 pass는 제거되지 않고, 끝 상태는 설정이 정한다. 텍스처는 그래프 뒤에도 산다.
TEST(RenderGraph_ImportsABorrowedDeviceTexture) {
    GraphBench bench;
    const graphics::TextureHandle borrowed = CreateBorrowed(bench);
    REQUIRE(!borrowed.IsNull());
    RenderGraph graph(bench.Next());
    GraphImportOptions options;
    options.finalAccess = ResourceAccess::SrvGraphics;
    auto target = graph.ImportDeviceTexture(borrowed, "Borrowed", options);
    REQUIRE(target);
    GraphPassAccesses accesses(graph);
    accesses.RenderTarget(target.Value());
    bool drawn = false;
    auto pass = graph.AddPass(
        DeviceImportPassName, GraphPassKind::Raster, GraphPassFlags::None, accesses,
        [&drawn, target = target.Value(), borrowed](GraphPassContext& context) noexcept {
            drawn = context.Texture(target) == borrowed;
            context.Commands().Draw(3);
        });
    REQUIRE(pass);
    REQUIRE(graph.Execute());
    CHECK(!graph.IsCulled(pass.Value()));
    CHECK(drawn);
    CHECK(bench.device.TextureAccess(borrowed) == ResourceAccess::SrvGraphics);
    CHECK(bench.device.ValidationErrorCount() == 0);
    bench.device.Retire(borrowed);
}

TEST(RenderGraph_RejectsDeadDeviceTexturesAndTheirExport) {
    GraphBench bench;
    const graphics::TextureHandle borrowed = CreateBorrowed(bench);
    REQUIRE(!borrowed.IsNull());
    {
        RenderGraph graph(bench.Next());
        auto missing = graph.ImportDeviceTexture({}, "Null");
        CHECK(!missing && missing.Error() == ErrorCode::InvalidArgument);
        CHECK(!graph.Execute());
    }

    {
        // 렌더 handle이 없어 내보낼 것이 없다.
        RenderGraph graph(bench.Next());
        auto target = graph.ImportDeviceTexture(borrowed, "Borrowed");
        REQUIRE(target);
        auto exported = graph.ExportTexture(target.Value());
        CHECK(!exported && exported.Error() == ErrorCode::InvalidArgument);
        CHECK(!graph.Execute());
    }

    {
        // 빈 렌더 handle은 렌더 handle이 없는 장치 텍스처와 같은 자원이 아니다.
        RenderGraph graph(bench.Next());
        REQUIRE(graph.ImportDeviceTexture(borrowed, "Borrowed"));
        CHECK(!graph.ImportTexture({}, "Null"));
        CHECK(!graph.Execute());
    }

    {
        // 텍스처의 구성과 선언이 다르다.
        RenderGraph graph(bench.Next());
        GraphImportOptions options;
        options.mipLevels = 2;
        auto wrong = graph.ImportDeviceTexture(borrowed, "WrongShape", options);
        CHECK(!wrong && wrong.Error() == ErrorCode::InvalidArgument);
        CHECK(!graph.Execute());
    }

    bench.device.Retire(borrowed);
    RenderGraph graph(bench.Next());
    auto retired = graph.ImportDeviceTexture(borrowed, "Retired");
    CHECK(!retired && retired.Error() == ErrorCode::StaleHandle);
    CHECK(!graph.Execute());
}

} // namespace render_graph_device_import_tests_file
