#include "../../RenderGraph/Tests/GraphTestSupport.h"

#include <Graphics/DeviceTypes.h>
#include <RenderGraph/GraphPassAccesses.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/VirtualShadowReads.h>
#include <TestSupport/Test.h>

// 그림자를 읽는 pass가 묶는 가상 그림자 자원의 시험이다(Docs/Design/VirtualShadows 8.3절).
namespace rocks::render::virtual_shadow_reads_tests {

using graphics::ResourceAccess;

TraceScopeName WritePass("Test.WriteVirtualShadowPool");
TraceScopeName ReadPass("Test.ReadVirtualShadows");

// 가상 그림자를 쓰지 않는 화면의 자원도 버퍼와 풀이 모두 있고, 그대로 읽을 수 있다.
TEST(VirtualShadowReads_EmptyIsReadable) {
    testing::GraphBench bench;
    RenderGraph graph(bench.Next());
    const auto reads = CreateEmptyVirtualShadowReads(graph);
    REQUIRE(reads);
    CHECK(!reads.Value().pages.IsNull() && !reads.Value().pool.IsNull());
    GraphPassAccesses accesses(graph);
    DeclareVirtualShadowReads(reads.Value(), ResourceAccess::SrvCompute, accesses);
    REQUIRE(graph.AddPass(ReadPass, GraphPassKind::Compute, GraphPassFlags::HasSideEffects,
                          accesses, [](GraphPassContext&) noexcept {}));
    REQUIRE(graph.Execute());
}

// 풀이 있으면 풀도 읽는다고 선언한다. 풀에 쓰는 pass가 그 앞에 남고, 읽기로 바뀐다.
TEST(VirtualShadowReads_DeclaresThePool) {
    testing::GraphBench bench;
    RenderGraph graph(bench.Next());
    auto reads = CreateEmptyVirtualShadowReads(graph);
    REQUIRE(reads);
    graphics::TextureDesc desc;
    desc.width = 4;
    desc.height = 4;
    desc.dimension = graphics::TextureDimension::Texture2DArray;
    desc.arraySize = 2;
    desc.format = graphics::PixelFormat::R32Uint;
    desc.usage = graphics::TextureUsage::Storage;
    const auto pool = graph.CreateTexture(desc, "Pool");
    REQUIRE(pool);
    reads.Value().pool = pool.Value();

    GraphPassAccesses writes(graph);
    writes.Texture(pool.Value(), ResourceAccess::UavCompute);
    const auto written = graph.AddPass(WritePass, GraphPassKind::Compute, GraphPassFlags::None,
                                       writes, [](GraphPassContext&) noexcept {});
    REQUIRE(written);
    GraphPassAccesses accesses(graph);
    DeclareVirtualShadowReads(reads.Value(), ResourceAccess::SrvCompute, accesses);
    REQUIRE(graph.AddPass(ReadPass, GraphPassKind::Compute, GraphPassFlags::HasSideEffects,
                          accesses, [](GraphPassContext&) noexcept {}));
    REQUIRE(graph.Execute());
    CHECK(!graph.IsCulled(written.Value()));
    CHECK(graph.Lifetime(pool.Value()).lastPass == 1u);
}

} // namespace rocks::render::virtual_shadow_reads_tests
