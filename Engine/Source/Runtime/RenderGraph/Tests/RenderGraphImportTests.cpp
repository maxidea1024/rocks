#include "GraphTestSupport.h"

#include <TestSupport/Test.h>

// 같은 handle을 여러 번 import하는 시험이다(Docs/Design/RenderBase 7.4절, Docs/Design/
// RenderTargetTexture 5.3절): 서로 모르는 두 코드의 쓰기와 읽기 사이에 전이와 기다림이
// 생긴다.
using namespace rocks;
namespace render_graph_import_tests_file {

using namespace rocks::render;
using namespace rocks::render::testing;
using graphics::ResourceAccess;
using Op = RecordingDevice::Op;

namespace {

TraceScopeName WriteName("Import.Write");
TraceScopeName ReadName("Import.Read");

constexpr uint32 VolumeSide = 8;

bool HasTransition(const RenderGraph& graph, uint32 pass, ResourceAccess before,
                   ResourceAccess after) noexcept {
    for (const GraphTransitionRecord& record : graph.Transitions()) {
        if (record.pass == pass && record.before == before && record.after == after) {
            return true;
        }
    }

    return false;
}

Result<GraphPass> AddReader(RenderGraph& graph, GraphTexture texture) noexcept {
    GraphPassAccesses accesses(graph);
    accesses.Texture(texture, ResourceAccess::SrvGraphics);
    auto output = graph.CreateTexture(TargetDesc(), "Reader");
    if (!output) {
        return Result<GraphPass>::Failure(output.Error());
    }

    accesses.RenderTarget(output.Value());
    return graph.AddPass(ReadName, GraphPassKind::Raster, GraphPassFlags::HasSideEffects, accesses,
                         [texture](GraphPassContext& pass) noexcept {
                             pass.Commands().SetTexture(graphics::ShaderStage::Pixel, 0,
                                                        pass.Texture(texture));
                             pass.Commands().Draw(3);
                         });
}

} // namespace

// 앞의 그래프 자원을 돌려주므로 쓰기와 읽기가 이어진다. 끝 상태는 마지막에 준 것이다.
TEST(RenderGraph_SameHandleImportsOnce) {
    GraphBench bench;
    const RenderHandle handle = bench.ExternalTarget();
    RenderGraph graph(bench.Next());
    auto written = graph.ImportTexture(handle, "Writer");
    GraphImportOptions options;
    options.finalAccess = ResourceAccess::SrvGraphics;
    auto read = graph.ImportTexture(handle, "Reader", options);
    auto again = graph.ImportTexture(handle, "Again");
    REQUIRE(written && read && again);
    CHECK(read.Value() == written.Value() && again.Value() == written.Value());

    GraphPassAccesses write(graph);
    write.RenderTarget(written.Value());
    REQUIRE(graph.AddPass(WriteName, GraphPassKind::Raster, GraphPassFlags::None, write,
                          [](GraphPassContext& pass) noexcept { pass.Commands().Draw(3); }));
    REQUIRE(AddReader(graph, read.Value()));
    REQUIRE(graph.Execute());
    CHECK(HasTransition(graph, 1, ResourceAccess::RenderTarget, ResourceAccess::SrvGraphics));
    CHECK(graph.Stats().validationErrors == 0 && bench.device.ValidationErrorCount() == 0);
}

// 앞 pass가 읽고 뒤 pass가 쓰는 것은 된다. 후처리 머티리얼이 자기 view의 출력 대상을 읽는 길이다.
TEST(RenderGraph_SameHandleReadThenWrite) {
    GraphBench bench;
    const RenderHandle handle = bench.ExternalTarget();
    RenderGraph graph(bench.Next());
    auto read = graph.ImportTexture(handle, "Reader");
    REQUIRE(read);
    REQUIRE(AddReader(graph, read.Value()));
    auto written = graph.ImportTexture(handle, "Writer");
    REQUIRE(written);
    GraphPassAccesses write(graph);
    write.RenderTarget(written.Value());
    REQUIRE(graph.AddPass(WriteName, GraphPassKind::Raster, GraphPassFlags::None, write,
                          [](GraphPassContext& pass) noexcept { pass.Commands().Draw(3); }));
    REQUIRE(graph.Execute());
    CHECK(HasTransition(graph, 1, ResourceAccess::SrvGraphics, ResourceAccess::RenderTarget));
    CHECK(graph.Stats().culledPasses == 0 && bench.device.ValidationErrorCount() == 0);
}

// 버퍼도 같다: 쓰기와 읽기가 따로 import해도 그 사이에 전이가 생긴다.
TEST(RenderGraph_SameBufferHandleImportsOnce) {
    constexpr uint64 BufferBytes = 64;
    GraphBench bench;
    graphics::BufferDesc desc;
    desc.size = BufferBytes;
    desc.usage = graphics::BufferUsage::Indirect | graphics::BufferUsage::ShaderWrite |
                 graphics::BufferUsage::Raw;
    const uint8 zeros[BufferBytes] = {};
    auto external = bench.device.CreateBuffer(desc, Span<const uint8>(zeros));
    auto handle = bench.handles.Reserve(RenderResourceKind::Buffer);
    REQUIRE(external && handle && bench.handles.BindBuffer(handle.Value(), external.Value()));

    RenderGraph graph(bench.Next());
    auto written = graph.ImportBuffer(handle.Value(), "Writer");
    auto read = graph.ImportBuffer(handle.Value(), "Reader");
    REQUIRE(written && read);
    CHECK(read.Value() == written.Value());
    GraphPassAccesses write(graph);
    write.Buffer(written.Value(), ResourceAccess::UavCompute);
    REQUIRE(graph.AddPass(WriteName, GraphPassKind::Compute, GraphPassFlags::None, write,
                          [](GraphPassContext& pass) noexcept { (void)pass; }));
    GraphPassAccesses arguments(graph);
    arguments.Buffer(read.Value(), ResourceAccess::IndirectArgs);
    REQUIRE(graph.AddPass(ReadName, GraphPassKind::Compute, GraphPassFlags::HasSideEffects,
                          arguments, [](GraphPassContext& pass) noexcept { (void)pass; }));
    REQUIRE(graph.Execute());
    CHECK(HasTransition(graph, 1, ResourceAccess::UavCompute, ResourceAccess::IndirectArgs));
    CHECK(bench.device.ValidationErrorCount() == 0);
}

// 다른 handle은 따로다. 다른 그래프의 import도 따로다.
TEST(RenderGraph_OtherHandlesImportSeparately) {
    GraphBench bench;
    const RenderHandle first = bench.ExternalTarget();
    const RenderHandle second = bench.ExternalTarget();
    RenderGraph graph(bench.Next());
    auto a = graph.ImportTexture(first, "A");
    auto b = graph.ImportTexture(second, "B");
    REQUIRE(a && b);
    CHECK(!(a.Value() == b.Value()));
    REQUIRE(graph.Execute());
}

// 이미 들인 텍스처를 handle만으로 찾는다. 찾는다고 들이지는 않는다.
TEST(RenderGraph_FindsImportedTextures) {
    GraphBench bench;
    const RenderHandle handle = bench.ExternalTarget();
    const RenderHandle other = bench.ExternalTarget();
    RenderGraph graph(bench.Next());
    CHECK(graph.FindImportedTexture(handle).IsNull());
    auto imported = graph.ImportTexture(handle, "Target");
    REQUIRE(imported);
    CHECK(graph.FindImportedTexture(handle) == imported.Value());
    CHECK(graph.FindImportedTexture(other).IsNull());
    CHECK(graph.FindImportedTexture({}).IsNull());
    REQUIRE(graph.Execute());
}

// 준비되지 않은 handle은 들이기 전에 알 수 있다. 묻는 것만으로 그래프가 실패하지 않는다.
TEST(RenderGraph_CanImportOnlyReadyHandles) {
    GraphBench bench;
    const RenderHandle ready = bench.ExternalTarget();
    auto pending = bench.handles.Reserve(RenderResourceKind::Texture);
    auto failed = bench.handles.Reserve(RenderResourceKind::Buffer);
    REQUIRE(pending && failed);
    REQUIRE(bench.handles.MarkFailed(failed.Value(), ErrorCode::Cancelled));
    RenderGraph graph(bench.Next());
    CHECK(graph.CanImport(ready));
    CHECK(!graph.CanImport(pending.Value()));
    CHECK(!graph.CanImport(failed.Value()));
    CHECK(!graph.CanImport({}));
    REQUIRE(graph.ImportTexture(ready, "Target"));
    CHECK(graph.CanImport(ready));
    CHECK(graph.Execute().IsOk());
    CHECK(!graph.CanImport(ready));
}

// 실패한 그래프가 내보낸 handle은 다음 그래프가 들일 수 없고, 묻지 않고 들이면 그 그래프도
// 실패한다.
TEST(RenderGraph_CannotImportExportsOfFailedGraph) {
    GraphBench bench;
    RenderHandle exported;
    {
        RenderGraph graph(bench.Next());
        auto texture = graph.CreateTexture(TargetDesc(), "History");
        REQUIRE(texture);
        GraphPassAccesses accesses(graph);
        accesses.RenderTarget(texture.Value());
        REQUIRE(graph.AddPass(WriteName, GraphPassKind::Raster, GraphPassFlags::None, accesses,
                              [](GraphPassContext& pass) noexcept { pass.Commands().Draw(3); }));
        auto handle = graph.ExportTexture(texture.Value());
        REQUIRE(handle);
        exported = handle.Value();
        CHECK(!graph.ImportTexture({}, "Missing"));
        CHECK(!graph.Execute());
    }

    {
        RenderGraph graph(bench.Next());
        CHECK(!graph.CanImport(exported));
        CHECK(graph.Execute().IsOk());
    }

    RenderGraph graph(bench.Next());
    CHECK(!graph.ImportTexture(exported, "History"));
    CHECK(!graph.Execute());
}

// 한 pass가 두 import로 같은 텍스처를 읽고 쓰면 장치에 닿기 전에 거절한다.
TEST(RenderGraph_SameHandleReadWriteConflicts) {
    GraphBench bench;
    const RenderHandle handle = bench.ExternalTarget();
    RenderGraph graph(bench.Next());
    auto target = graph.ImportTexture(handle, "Target");
    auto source = graph.ImportTexture(handle, "Source");
    REQUIRE(target && source);
    GraphPassAccesses accesses(graph);
    accesses.Texture(source.Value(), ResourceAccess::SrvGraphics).RenderTarget(target.Value());
    CHECK(graph
              .AddPass(WriteName, GraphPassKind::Raster, GraphPassFlags::None, accesses,
                       [](GraphPassContext& pass) noexcept { (void)pass; })
              .Error() == ErrorCode::InvalidArgument);
}

// compute queue가 쓴 것을 다른 import로 읽어도 graphics queue가 기다린다.
TEST(RenderGraph_SameHandleWaitsForAsyncCompute) {
    GraphBench bench;
    bench.device.SetAsyncCompute(true);
    graphics::TextureDesc texture = TargetDesc();
    texture.usage = graphics::TextureUsage::RenderTarget | graphics::TextureUsage::Storage;
    const RenderHandle handle = bench.ExternalTexture(texture);
    RenderGraphDesc desc = bench.Next();
    desc.asyncCompute = GraphAsyncCompute::Always;
    RenderGraph graph(desc);
    auto written = graph.ImportTexture(handle, "Writer");
    auto read = graph.ImportTexture(handle, "Reader");
    REQUIRE(written && read);
    GraphPassAccesses write(graph);
    write.Texture(written.Value(), ResourceAccess::UavCompute);
    REQUIRE(graph.AddPass(WriteName, GraphPassKind::AsyncCompute, GraphPassFlags::None, write,
                          [](GraphPassContext& pass) noexcept { pass.Commands().Dispatch(1); }));
    REQUIRE(AddReader(graph, read.Value()));
    REQUIRE(graph.Execute());
    CHECK(graph.Stats().asyncComputePasses == 1 && bench.Count(Op::QueueWait) >= 1);
    CHECK(bench.device.ValidationErrorCount() == 0);
}

// 모양이 다르면 거절한다. 깊이는 아는 쪽의 것을 쓴다.
TEST(RenderGraph_SameHandleImportShapes) {
    GraphBench bench;
    graphics::TextureDesc desc = TargetDesc(VolumeSide, 2);
    desc.dimension = graphics::TextureDimension::Texture3D;
    desc.depth = VolumeSide;
    const RenderHandle handle = bench.ExternalTexture(desc);
    RenderGraph graph(bench.Next());
    GraphImportOptions options;
    options.mipLevels = 2;
    auto volume = graph.ImportTexture(handle, "Volume", options);
    REQUIRE(volume);
    options.depth = VolumeSide;
    auto deep = graph.ImportTexture(handle, "Deep", options);
    REQUIRE(deep);
    CHECK(deep.Value() == volume.Value());
    // 깊이를 안 뒤에는 깊이 한 장에 그릴 수 있다.
    GraphColorTarget slice;
    slice.texture = volume.Value();
    slice.mipLevel = 1;
    slice.slice = VolumeSide / 2 - 1;
    GraphPassAccesses accesses(graph);
    accesses.ColorTarget(slice);
    CHECK(graph.AddPass(WriteName, GraphPassKind::Raster, GraphPassFlags::None, accesses,
                        [](GraphPassContext& pass) noexcept { pass.Commands().Draw(3); }));
    REQUIRE(graph.Execute());
    CHECK(bench.device.ValidationErrorCount() == 0);

    RenderGraph other(bench.Next());
    REQUIRE(other.ImportTexture(handle, "Volume", options));
    options.depth = VolumeSide / 2;
    CHECK(other.ImportTexture(handle, "Shallow", options).Error() == ErrorCode::InvalidArgument);
    CHECK(ContainsText(other.LastError(), "already imported it as 'Volume'"));

    // 깊이가 있으면 층은 하나다.
    RenderGraph third(bench.Next());
    options.slices = 2;
    CHECK(third.ImportTexture(handle, "Layers", options).Error() == ErrorCode::InvalidArgument);
}

} // namespace render_graph_import_tests_file
