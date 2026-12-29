#include "GraphTestSupport.h"

#include <Base/NumericLimits.h>
#include <RenderGraph/CopyTextureRegionPass.h>
#include <RenderGraph/GraphPassAccesses.h>
#include <TestSupport/Test.h>

// 그래프 안의 텍스처 일부 복사 시험이다(Docs/Design/VirtualTexture 4.1절).
using namespace rocks;
namespace copy_texture_region_pass_tests_file {

using namespace rocks::render;
using namespace rocks::render::testing;
using graphics::PixelFormat;
using graphics::ResourceAccess;
using graphics::TextureCopyRegion;
using Op = RecordingDevice::Op;

namespace {

TraceScopeName RegionDrawName("CopyRegion.Draw");
TraceScopeName RegionCopyName("CopyRegion.Copy");

constexpr uint32 RegionSide = 16;
constexpr uint32 RegionMips = 3;

TextureCopyRegion Tile(IntVec2 from, IntVec2 to, uint32 destinationMip = 0) noexcept {
    TextureCopyRegion region;
    region.sourceOffset = from;
    region.destinationOffset = to;
    region.destinationMip = destinationMip;
    region.size = IntVec2(4, 4);
    return region;
}

void AddRegionDraw(RenderGraph& graph, GraphTexture target, uint32 mip = 0) noexcept {
    GraphColorTarget color;
    color.texture = target;
    color.mipLevel = mip;
    GraphPassAccesses accesses(graph);
    accesses.ColorTarget(color);
    (void)graph.AddPass(RegionDrawName, GraphPassKind::Raster, GraphPassFlags::None, accesses,
                        [](GraphPassContext& pass) noexcept { pass.Commands().Draw(3); });
}

} // namespace

// 닿는 mip만 복사 상태로 바뀌고, 사각형은 차례와 값이 그대로 장치에 간다. 부른 쪽 배열은 실행 전에
// 바뀌어도 된다.
TEST(RenderGraph_CopyTextureRegions) {
    GraphBench bench;
    const RenderHandle pool = bench.ExternalTexture(TargetDesc(RegionSide, RegionMips));
    RenderGraph graph(bench.Next());
    GraphImportOptions options;
    options.mipLevels = RegionMips;
    auto destination = graph.ImportTexture(pool, "Pool", options);
    auto source = graph.CreateTexture(TargetDesc(RegionSide), "Source");
    REQUIRE((destination && source));
    AddRegionDraw(graph, source.Value());
    TextureCopyRegion regions[] = {Tile({0, 0}, {8, 4}), Tile({4, 0}, {0, 0}),
                                   Tile({8, 8}, {4, 4}, 1)};
    const TextureCopyRegion expected[] = {regions[0], regions[1], regions[2]};
    REQUIRE(AddCopyTextureRegionPass(graph, RegionCopyName, destination.Value(), source.Value(),
                                     Span<const TextureCopyRegion>(regions, 3)));
    for (TextureCopyRegion& region : regions) {
        region = {};
    }

    REQUIRE(graph.Execute());
    // 원본을 그린 pass가 살아남는다.
    CHECK(graph.Stats().culledPasses == 0 && graph.Stats().validationErrors == 0);
    const auto copies = bench.device.TextureRegionCopies();
    REQUIRE(copies.Size() == 3);
    for (usize index = 0; index < copies.Size(); ++index) {
        CHECK(copies[index].region == expected[index]);
        CHECK(copies[index].destination == bench.DeviceTexture(pool));
        CHECK(copies[index].source != copies[index].destination);
    }

    uint32 destinationMips = 0;
    for (const GraphTransitionRecord& record : graph.Transitions()) {
        if (record.after == ResourceAccess::CopyDestination) {
            destinationMips += record.mipCount;
            CHECK(record.firstMip + record.mipCount <= 2);
        }
    }

    CHECK(destinationMips == 2);
    CHECK(bench.device.ValidationErrorCount() == 0);
}

// 대상의 일부만 쓰므로 대상을 먼저 쓴 pass도 결과에 필요하다.
TEST(RenderGraph_CopyTextureRegionKeepsEarlierWrites) {
    GraphBench bench;
    const RenderHandle sink = bench.ExternalTexture(TargetDesc(RegionSide));
    RenderGraph graph(bench.Next());
    auto output = graph.ImportTexture(sink, "Output", GraphImportOptions{});
    auto middle = graph.CreateTexture(TargetDesc(RegionSide), "Middle");
    auto source = graph.CreateTexture(TargetDesc(RegionSide), "Source");
    REQUIRE((output && middle && source));
    AddRegionDraw(graph, middle.Value());
    AddRegionDraw(graph, source.Value());
    const TextureCopyRegion region = Tile({0, 0}, {4, 4});
    const Span<const TextureCopyRegion> one(&region, 1);
    REQUIRE(AddCopyTextureRegionPass(graph, RegionCopyName, middle.Value(), source.Value(), one));
    REQUIRE(AddCopyTextureRegionPass(graph, RegionCopyName, output.Value(), middle.Value(), one));
    REQUIRE(graph.Execute());
    CHECK(graph.Stats().culledPasses == 0);
    CHECK(bench.Count(Op::Draw) == 2);
    CHECK(bench.Count(Op::CopyTextureRegion) == 2);
    CHECK(bench.device.ValidationErrorCount() == 0);
}

// 장치는 지금 패스에 붙은 텍스처의 다른 mip도 복사하지 못한다. 그래프가 복사 앞에서 기록을 새로
// 연다.
TEST(RenderGraph_CopyTextureRegionLeavesTheAttachment) {
    GraphBench bench;
    const RenderHandle pool = bench.ExternalTexture(TargetDesc(RegionSide, RegionMips));
    const RenderHandle blocks = bench.ExternalTexture(TargetDesc(RegionSide));
    RenderGraph graph(bench.Next());
    GraphImportOptions options;
    options.mipLevels = RegionMips;
    auto destination = graph.ImportTexture(pool, "Pool", options);
    auto source = graph.ImportTexture(blocks, "Blocks", GraphImportOptions{});
    REQUIRE((destination && source));
    AddRegionDraw(graph, destination.Value());
    const TextureCopyRegion region = Tile({0, 0}, {0, 0}, 1);
    REQUIRE(AddCopyTextureRegionPass(graph, RegionCopyName, destination.Value(), source.Value(),
                                     Span<const TextureCopyRegion>(&region, 1)));
    REQUIRE(graph.Execute());
    const usize copy = bench.IndexOf(Op::CopyTextureRegion);
    const usize drawEnd = bench.IndexOf(Op::EndFrame);
    REQUIRE(copy != NumericLimits<usize>::Max());
    CHECK(drawEnd < copy);
    CHECK(bench.device.ValidationErrorCount() == 0);
}

// 그래프 안에서 만든 압축 텍스처를 복사로 채워 읽는다. heap 자리를 나눠 쓰지 않는다.
TEST(RenderGraph_CopyFilledTexture) {
    GraphBench bench;
    bench.device.MutableCaps().features.textureRegionCopyReinterpret = true;
    RenderGraph graph(bench.Next());
    graphics::TextureDesc filled;
    filled.width = RegionSide;
    filled.height = RegionSide;
    filled.format = PixelFormat::BC1Unorm;
    filled.usage = graphics::TextureUsage::CopyDestination;
    graphics::TextureDesc blocks = TargetDesc(RegionSide / 4);
    blocks.format = PixelFormat::RGBA16Uint;
    auto destination = graph.CreateTexture(filled, "Filled");
    auto source = graph.CreateTexture(blocks, "Blocks");
    auto target = graph.CreateTexture(TargetDesc(RegionSide), "Target");
    REQUIRE((destination && source && target));
    AddRegionDraw(graph, source.Value());
    const TextureCopyRegion region = Tile({0, 0}, {0, 0});
    REQUIRE(AddCopyTextureRegionPass(graph, RegionCopyName, destination.Value(), source.Value(),
                                     Span<const TextureCopyRegion>(&region, 1)));
    GraphPassAccesses reads(graph);
    reads.Texture(destination.Value(), ResourceAccess::SrvGraphics).RenderTarget(target.Value());
    REQUIRE(graph.AddPass(RegionDrawName, GraphPassKind::Raster, GraphPassFlags::HasSideEffects,
                          reads, [](GraphPassContext& pass) noexcept { pass.Commands().Draw(3); }));
    REQUIRE(graph.Execute());
    CHECK(graph.Stats().culledPasses == 0 && graph.Stats().validationErrors == 0);
    CHECK(bench.Count(Op::CopyTextureRegion) == 1);
    CHECK(bench.device.ValidationErrorCount() == 0);
}

// 업로드와 그 밖의 쓰기는 받지 않는다.
TEST(RenderGraph_CopyFilledTextureRejectsOtherWrites) {
    GraphBench bench;
    {
        RenderGraph graph(bench.Next());
        graphics::TextureDesc blocks;
        blocks.width = RegionSide;
        blocks.height = RegionSide;
        blocks.format = PixelFormat::BC1Unorm;
        blocks.usage = graphics::TextureUsage::CopyDestination;
        auto texture = graph.CreateTexture(blocks, "Filled");
        REQUIRE(texture);
        const uint8 bytes[RegionSide * RegionSide / 2] = {};
        CHECK(graph.UploadTexture(texture.Value(), 0, Span<const uint8>(bytes)).Error() ==
              ErrorCode::Unsupported);
        // 거절한 선언은 그래프의 오류로 남는다.
        CHECK(!graph.Execute());
    }

    RenderGraph graph(bench.Next());
    graphics::TextureDesc filled = TargetDesc(RegionSide);
    filled.usage = graphics::TextureUsage::CopyDestination;
    auto texture = graph.CreateTexture(filled, "Filled");
    REQUIRE(texture);
    GraphPassAccesses target(graph);
    target.RenderTarget(texture.Value());
    CHECK(!graph.AddPass(RegionDrawName, GraphPassKind::Raster, GraphPassFlags::HasSideEffects,
                         target, [](GraphPassContext& pass) noexcept { pass.Commands().Draw(3); }));
    CHECK(ContainsText(graph.LastError(), "is not a render target graph texture"));
    GraphPassAccesses storage(graph);
    storage.Texture(texture.Value(), ResourceAccess::UavCompute);
    CHECK(!graph.AddPass(RegionDrawName, GraphPassKind::Compute, GraphPassFlags::HasSideEffects,
                         storage, [](GraphPassContext&) noexcept {}));
    CHECK(ContainsText(graph.LastError(), "only copy passes fill it"));
}

TEST(RenderGraph_CopyTextureRegionRejects) {
    GraphBench bench;
    const RenderHandle pool = bench.ExternalTexture(TargetDesc(RegionSide));
    const RenderHandle blocks = bench.ExternalTexture(TargetDesc(RegionSide));
    RenderGraph graph(bench.Next());
    auto destination = graph.ImportTexture(pool, "Pool", GraphImportOptions{});
    auto source = graph.ImportTexture(blocks, "Blocks", GraphImportOptions{});
    REQUIRE((destination && source));
    const TextureCopyRegion region = Tile({0, 0}, {0, 0});
    const Span<const TextureCopyRegion> one(&region, 1);
    auto empty =
        AddCopyTextureRegionPass(graph, RegionCopyName, destination.Value(), source.Value(), {});
    CHECK((!empty && empty.Error() == ErrorCode::InvalidArgument));
    auto same =
        AddCopyTextureRegionPass(graph, RegionCopyName, source.Value(), source.Value(), one);
    CHECK((!same && same.Error() == ErrorCode::InvalidArgument));
    // 그래프는 그대로 쓸 수 있다.
    CHECK(graph.PassCount() == 0);
    REQUIRE(
        AddCopyTextureRegionPass(graph, RegionCopyName, destination.Value(), source.Value(), one));
    CHECK(graph.Execute());
    CHECK(bench.Count(Op::CopyTextureRegion) == 1);
}

} // namespace copy_texture_region_pass_tests_file
