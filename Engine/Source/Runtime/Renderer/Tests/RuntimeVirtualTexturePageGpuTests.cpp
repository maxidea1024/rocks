#include "../../RenderBase/Tests/RegistryShaderSet.h"
#include "../../RenderGraph/Tests/GraphTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Memory/UniquePtr.h>
#include <RenderBase/EngineShaderTypes.h>
#include <RenderBase/PipelineCache.h>
#include <RenderGraph/GraphPassAccesses.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/RuntimeVirtualTexturePageGpu.h>
#include <Renderer/RuntimeVirtualTextures.h>
#include <RendererShaders/RendererShaderTypes.h>
#include <RendererShaders/VirtualTextureShaderTypes.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

#include "../../RenderBase/Tests/CapturedLogs.h"

// 그린 페이지를 압축하거나 모아 풀로 복사하는 pass의 시험이다(Docs/Design/VirtualTexture 6.5절).
// 기록 장치로 pass와 복사의 자리를 본다. 색은 Sandbox self-test가 본다.
using namespace rocks;
using namespace rocks::render;
using render::testing::CapturedLogs;

namespace runtime_virtual_texture_page_gpu_tests_file {

using graphics::PixelFormat;
using graphics::PixelFormatCaps;
using Op = render::testing::RecordingDevice::Op;

constexpr uint32 TileSize = 128;
constexpr uint32 Border = 4;
constexpr int32 Padded = 136;
constexpr uint32 PoolColumns = 4;

TraceScopeName DrawName("RuntimeVirtualTexturePageGpuTests.Draw");

// 등록부로 만든 셰이더 집합은 퍼뮤테이션마다 바인딩이 같다. 시험하는 종류의 것만 적는다.
VirtualTextureContent boundContent = VirtualTextureContent::BaseColor;

// 쿠킹처럼 파라미터 구조체의 멤버를 이름으로 찾아 적는다.
bool AddResource(shader::ShaderBindingLayout& layout, const shader::ShaderParameterLayout& members,
                 StringView name, uint16 slot, shader::ShaderResourceKind kind,
                 shader::ShaderComponentType component) noexcept {
    shader::ShaderBindingResource resource;
    resource.kind = kind;
    resource.slot = slot;
    resource.name = name;
    resource.shape = shader::ShaderResourceShape::Texture2D;
    resource.component = component;
    for (const shader::ShaderParameterResource& member : members.resources) {
        if (member.name == name) {
            resource.structId = members.structId;
            resource.memberOffset = member.offset;
            return layout.resources.TryPushBack(resource).IsOk();
        }
    }

    return false;
}

bool AddOutputs(shader::ShaderBindingLayout& layout, const shader::ShaderParameterLayout& members,
                Span<const StringView> names, shader::ShaderComponentType component) noexcept {
    for (usize index = 0; index < names.Size(); ++index) {
        if (!AddResource(layout, members, names[index], static_cast<uint16>(index),
                         shader::ShaderResourceKind::StorageImage, component)) {
            return false;
        }
    }

    return true;
}

bool FillStoreLayout(const shader::ShaderTypeDesc& type,
                     shader::ShaderBindingLayout& layout) noexcept {
    const bool isCompress = type.nameHash == RuntimeVirtualTextureCompressComputeType.hash;
    if (!isCompress && type.nameHash != RuntimeVirtualTexturePackComputeType.hash) {
        return true;
    }

    const shader::ShaderParameterLayout& members = type.parameterLayouts[0];
    const bool isColor = boundContent == VirtualTextureContent::BaseColor;
    const StringView inputs[] = {"pageTargets_target0", "pageTargets_target1",
                                 "pageTargets_target2"};
    const usize inputCount = isColor ? 1u : 3u;
    for (usize index = 0; index < inputCount; ++index) {
        if (!AddResource(layout, members, inputs[index], static_cast<uint16>(index),
                         shader::ShaderResourceKind::SampledTexture,
                         shader::ShaderComponentType::Float)) {
            return false;
        }
    }

    const StringView blocks[] = {"runtimeVirtualTextureSmallBlocks",
                                 "runtimeVirtualTextureLargeBlocks0",
                                 "runtimeVirtualTextureLargeBlocks1"};
    const StringView layers[] = {"runtimeVirtualTextureLayer0", "runtimeVirtualTextureLayer1",
                                 "runtimeVirtualTextureLayer2"};
    return isCompress
               ? AddOutputs(layout, members, Span<const StringView>(blocks, isColor ? 1u : 3u),
                            shader::ShaderComponentType::Uint)
               : AddOutputs(layout, members, layers, shader::ShaderComponentType::Float);
}

// 쿠킹한 셰이더 집합은 D3D12이므로 BC만 있다.
struct StoreBench {
    explicit StoreBench(VirtualTextureContent content) noexcept {
        boundContent = content;
        graphs.device.SetPixelFormatCaps(
            PixelFormatCaps::Sampled | PixelFormatCaps::Filterable | PixelFormatCaps::RenderTarget |
            PixelFormatCaps::Blendable | PixelFormatCaps::StorageWrite);
        graphs.device.MutableCaps().features.computeShaders = true;
        graphs.device.MutableCaps().features.textureRegionCopyReinterpret = true;
        graphs.device.MutableCaps().limits.textureSize2D = 16384;
        if (!registry.Register(EngineShaderTypes()) || !registry.Register(RendererShaderTypes()) ||
            !registry.RegisterVertexInputTypes(RendererVertexInputTypes()) || !registry.Freeze()) {
            return;
        }

        auto made = UniquePtr<render::testing::RegistryShaderSet>::TryMake(
            graphs.allocator, graphs.allocator, graphs.device, registry, &FillStoreLayout,
            shader::ShaderFeaturePixelStorage);
        auto pipelines =
            UniquePtr<PipelineCache>::TryMake(graphs.allocator, graphs.allocator, graphs.device);
        if (made && pipelines) {
            shaders = Move(made.Value());
            cache = Move(pipelines.Value());
            isReady = shaders->ready;
            store.SetShaders(shaders->set);
        }
    }

    ~StoreBench() noexcept {
        if (cache) {
            cache->Clear();
        }

        if (shaders) {
            shaders->set.Retire();
        }
    }

    RuntimeVirtualTextureShape Shape(bool compress, bool lowQuality = false) const noexcept {
        RuntimeVirtualTextureShape shape;
        shape.values.content = boundContent;
        shape.values.compressTextures = compress;
        shape.values.useLowQualityCompression = lowQuality;
        shape.layout = ChooseRuntimeVirtualTextureLayout(graphs.device, shape.values);
        shape.layout.pool.tileSize = TileSize;
        shape.layout.pool.border = Border;
        return shape;
    }

    // 격자를 만들고 그리는 pass 하나와 넣는 pass들을 돌린다. tiles는 풀의 자리다. 오류면 그
    // 코드다.
    ErrorCode Run(const RuntimeVirtualTextureShape& shape, Span<const uint32> tiles,
                  bool clear = true) noexcept {
        RenderGraph graph(graphs.Next());
        const VirtualTexturePoolLayout& pool = shape.layout.pool;
        GraphTexture layers[VirtualTextureMaxLayers];
        for (uint32 layer = 0; layer < pool.layerCount; ++layer) {
            graphics::TextureDesc desc;
            desc.width = PoolColumns * Padded;
            desc.height = PoolColumns * Padded;
            desc.format = pool.layers[layer];
            desc.usage = graphics::TextureUsage::CopyDestination;
            poolHandles[layer] = graphs.ExternalTexture(desc);
            auto imported = graph.ImportTexture(poolHandles[layer], "Pool");
            if (!imported) {
                return imported.Error();
            }

            layers[layer] = imported.Value();
        }

        Array<VirtualTexturePageTarget> pages(graphs.allocator);
        for (const uint32 tile : tiles) {
            VirtualTexturePageTarget page;
            page.tile = tile;
            if (!pages.TryPushBack(page)) {
                return ErrorCode::OutOfMemory;
            }
        }

        const RuntimeVirtualTexturePageGrid grid = RuntimeVirtualTexturePageGrid::Make(
            graphs.device.Caps().limits, pool.PaddedTileSize(), static_cast<uint32>(tiles.Size()));
        auto textures = RuntimeVirtualTexturePageGpu::CreateTextures(
            graph, grid,
            ChooseRuntimeVirtualTexturePageTargets(graphs.device, shape.values.content,
                                                   shape.layout));
        if (!textures) {
            return textures.Error();
        }

        GraphPassAccesses accesses(graph);
        textures.Value().Declare(accesses, clear);
        auto drawn =
            graph.AddPass(DrawName, GraphPassKind::Raster, GraphPassFlags::None, accesses,
                          [](GraphPassContext& pass) noexcept { pass.Commands().Draw(3); });
        if (!drawn) {
            return drawn.Error();
        }

        const VirtualTextureProduceContext context{
            graph,       graphs.device, pool, Span<const GraphTexture>(layers, pool.layerCount),
            PoolColumns, graphs.frame};
        if (auto stored =
                store.AddStorePasses(*cache, shape, context, textures.Value(), pages.View());
            !stored) {
            return stored.Error();
        }

        if (auto executed = graph.Execute(); !executed) {
            return executed.Error();
        }

        CHECK(graph.Stats().culledPasses == 0 && graph.Stats().validationErrors == 0);
        CHECK(graphs.device.ValidationErrorCount() == 0);
        return ErrorCode::None;
    }

    // 마지막 dispatch의 묶음 수다.
    uint64 LastDispatch() const noexcept {
        uint64 value = 0;
        for (const render::testing::RecordingDevice::Call& call : graphs.device.Calls()) {
            value = call.op == Op::Dispatch ? call.value : value;
        }

        return value;
    }

    render::testing::GraphBench graphs;
    shader::ShaderTypeRegistry registry{graphs.allocator};
    UniquePtr<render::testing::RegistryShaderSet> shaders;
    UniquePtr<PipelineCache> cache;
    RuntimeVirtualTexturePageGpu store{graphs.allocator};
    RenderHandle poolHandles[VirtualTextureMaxLayers];
    bool isReady = false;
};

TEST(RuntimeVirtualTexturePageGrid_GrowsByPowersOfTwo) {
    graphics::DeviceLimits limits;
    limits.textureSize2D = 16384;
    // 2048에 136이 열다섯 들어가므로 축마다 여덟이다.
    CHECK(RuntimeVirtualTexturePageGrid::Capacity(limits, 136) == 64);
    CHECK(RuntimeVirtualTexturePageGrid::Make(limits, 136, 0).IsEmpty());
    CHECK(RuntimeVirtualTexturePageGrid::Make(limits, 136, 65).IsEmpty());
    const struct {
        uint32 pages;
        IntVec2 cells;
        IntVec2 used;
    } cases[] = {{1, {1, 1}, {1, 1}}, {2, {2, 1}, {2, 1}}, {3, {2, 2}, {2, 2}},
                 {5, {4, 2}, {4, 2}}, {9, {4, 4}, {4, 3}}, {33, {8, 8}, {8, 5}},
                 {64, {8, 8}, {8, 8}}};
    for (const auto& expected : cases) {
        const auto grid = RuntimeVirtualTexturePageGrid::Make(limits, 136, expected.pages);
        CHECK(grid.cells == expected.cells);
        CHECK(grid.Size() == IntVec2(expected.cells.x * 136, expected.cells.y * 136));
        CHECK(grid.UsedSize(expected.pages) ==
              IntVec2(expected.used.x * 136, expected.used.y * 136));
    }

    const auto grid = RuntimeVirtualTexturePageGrid::Make(limits, 136, 6);
    CHECK(grid.Origin(0) == IntVec2(0, 0));
    CHECK(grid.Origin(3) == IntVec2(3 * 136, 0));
    CHECK(grid.Origin(5) == IntVec2(136, 136));
    CHECK(grid.UsedSize(0) == IntVec2(0, 0));

    // 큰 타일은 하나씩 그린다. 장치의 텍스처보다 크면 그릴 수 없다.
    CHECK(RuntimeVirtualTexturePageGrid::Capacity(limits, 1032) == 1);
    CHECK(RuntimeVirtualTexturePageGrid::Capacity(limits, 4104) == 1);
    CHECK(RuntimeVirtualTexturePageGrid::Capacity(limits, 0) == 0);
    limits.textureSize2D = 1024;
    CHECK(RuntimeVirtualTexturePageGrid::Capacity(limits, 1032) == 0);
    CHECK(RuntimeVirtualTexturePageGrid::Capacity(limits, 136) == 16);
}

// 압축하면 격자의 블록 텍스처에서 layer마다 타일의 자리로 옮긴다. 원본의 단위는 블록이다.
TEST(RuntimeVirtualTexturePageGpu_CompressesAndCopiesTiles) {
    StoreBench bench(VirtualTextureContent::BaseColorNormalSpecularYCoCg);
    REQUIRE(bench.isReady);
    const RuntimeVirtualTextureShape shape = bench.Shape(true);
    REQUIRE((shape.layout.compression == RuntimeVirtualTextureCompression::Bc &&
             shape.layout.pool.layerCount == 3));
    const uint32 tiles[] = {5, 0, 14};
    REQUIRE(bench.Run(shape, tiles) == ErrorCode::None);
    CHECK(bench.graphs.Count(Op::Dispatch) == 1);
    CHECK(bench.graphs.Count(Op::SetWritableTexture) == 3);
    // 2 × 2 칸이 모두 쓰인다: 한 변이 블록 68개다.
    CHECK(bench.LastDispatch() == render::testing::RecordingDevice::DispatchValue(9, 17, 1));

    const auto copies = bench.graphs.device.TextureRegionCopies();
    REQUIRE(copies.Size() == 9);
    const IntVec2 sources[] = {{0, 0}, {34, 0}, {0, 34}};
    const IntVec2 destinations[] = {{Padded, Padded}, {0, 0}, {2 * Padded, 3 * Padded}};
    for (usize index = 0; index < copies.Size(); ++index) {
        const auto& copy = copies[index];
        const usize page = index % 3;
        CHECK(copy.destination == bench.graphs.DeviceTexture(bench.poolHandles[index / 3]));
        CHECK(copy.region.sourceOffset == sources[page]);
        CHECK(copy.region.destinationOffset == destinations[page]);
        CHECK(copy.region.size == IntVec2(34, 34));
    }

    CHECK(!(copies[0].source == copies[3].source) && !(copies[3].source == copies[6].source));
}

// 압축하지 않는 풀은 채널을 모은 뒤 texel 그대로 옮긴다. 쓰지 않는 칸은 모으지 않는다.
TEST(RuntimeVirtualTexturePageGpu_PacksPlainPools) {
    StoreBench bench(VirtualTextureContent::BaseColorNormalSpecularYCoCg);
    REQUIRE(bench.isReady);
    const RuntimeVirtualTextureShape shape = bench.Shape(false);
    REQUIRE(shape.layout.compression == RuntimeVirtualTextureCompression::None);
    const uint32 tiles[] = {1, 2, 3, 4, 5, 6, 7, 8, 9};
    REQUIRE(bench.Run(shape, tiles) == ErrorCode::None);
    CHECK(bench.graphs.Count(Op::Dispatch) == 1);
    CHECK(bench.graphs.Count(Op::SetWritableTexture) == 3);
    // 4 × 4 칸 가운데 세 줄이다.
    CHECK(bench.LastDispatch() == render::testing::RecordingDevice::DispatchValue(68, 51, 1));
    const auto copies = bench.graphs.device.TextureRegionCopies();
    REQUIRE(copies.Size() == 27);
    CHECK(copies[8].region.sourceOffset == IntVec2(0, 2 * Padded));
    CHECK(copies[8].region.destinationOffset == IntVec2(Padded, 2 * Padded));
    CHECK(copies[8].region.size == IntVec2(Padded, Padded));
}

// target과 layer의 배치가 같은 종류는 compute 없이 옮긴다.
TEST(RuntimeVirtualTexturePageGpu_CopiesMatchingTargets) {
    {
        StoreBench bench(VirtualTextureContent::WorldHeight);
        REQUIRE(bench.isReady);
        const uint32 tiles[] = {3};
        REQUIRE(bench.Run(bench.Shape(true), tiles) == ErrorCode::None);
        CHECK(bench.graphs.Count(Op::Dispatch) == 0);
        CHECK(bench.graphs.device.TextureRegionCopies().Size() == 1);
    }

    StoreBench bench(VirtualTextureContent::BaseColorNormalRoughness);
    REQUIRE(bench.isReady);
    const RuntimeVirtualTextureShape shape = bench.Shape(true, true);
    REQUIRE(shape.layout.compression == RuntimeVirtualTextureCompression::LowQuality);
    const uint32 tiles[] = {0, 1};
    REQUIRE(bench.Run(shape, tiles, false) == ErrorCode::None);
    CHECK(bench.graphs.Count(Op::Dispatch) == 0);
    CHECK(bench.graphs.device.TextureRegionCopies().Size() == 4);
}

// 셰이더는 종류마다 한 번 열고, 집합을 바꾸면 다시 연다. 열 때는 자원 map을 할당한다.
TEST(RuntimeVirtualTexturePageGpu_ReusesShaders) {
    StoreBench bench(VirtualTextureContent::BaseColor);
    REQUIRE(bench.isReady);
    const RuntimeVirtualTextureShape shape = bench.Shape(true);
    test::NFailAllocator memory(bench.graphs.allocator);
    RuntimeVirtualTexturePageGpu store(memory);
    CHECK(store.Open(*bench.cache, shape).Error() == ErrorCode::NotReady);
    store.SetShaders(bench.shaders->set);
    // 할당 실패는 기억하지 않는다.
    memory.FailOnAttempt(1);
    CHECK(store.Open(*bench.cache, shape).Error() == ErrorCode::OutOfMemory);
    memory.DisableFailure();
    REQUIRE(store.Open(*bench.cache, shape).IsOk());
    const usize opened = memory.Attempts();
    REQUIRE(store.Open(*bench.cache, shape).IsOk());
    CHECK(memory.Attempts() == opened);
    store.SetShaders(bench.shaders->set);
    REQUIRE(store.Open(*bench.cache, shape).IsOk());
    CHECK(memory.Attempts() > opened);
    store.Close();
    CHECK(store.Open(*bench.cache, shape).Error() == ErrorCode::NotReady);
}

// 엔진 셰이더에 없는 종류는 한 번만 알리고, 새 집합에서 다시 찾는다. 셰이더가 필요 없는 배치는
// 그대로 쓴다.
TEST(RuntimeVirtualTexturePageGpu_ReportsMissingShadersOnce) {
    StoreBench bench(VirtualTextureContent::BaseColor);
    REQUIRE(bench.isReady);
    // 픽셀 저장 기능이 없는 라이브러리에는 이 셰이더들이 담기지 않는다.
    render::testing::RegistryShaderSet old(bench.graphs.allocator, bench.graphs.device,
                                           bench.registry, &FillStoreLayout);
    REQUIRE(old.ready);
    CapturedLogs captured;
    LogInstallScope installed(captured.logs);
    bench.store.SetShaders(old.set);
    const RuntimeVirtualTextureShape shape = bench.Shape(true);
    const uint32 tiles[] = {0};
    CHECK(bench.store.Open(*bench.cache, shape).Error() == ErrorCode::NotFound);
    CHECK(bench.store.Open(*bench.cache, shape).Error() == ErrorCode::NotFound);
    CHECK(bench.Run(shape, tiles) == ErrorCode::NotFound);
    CHECK(captured.CountAll(LogLevel::Error) == 1);
    CHECK(bench.store.Open(*bench.cache, bench.Shape(false)).IsOk());
    bench.store.SetShaders(bench.shaders->set);
    CHECK(bench.Run(shape, tiles) == ErrorCode::None);
    CHECK(captured.CountAll(LogLevel::Error) == 1);
    old.set.Retire();
}

// 장치가 거부한 파이프라인은 페이지를 그리기 전에 알고, 다음 집합까지 다시 만들지 않는다.
TEST(RuntimeVirtualTexturePageGpu_RemembersARejectedPipeline) {
    StoreBench bench(VirtualTextureContent::BaseColor);
    REQUIRE(bench.isReady);
    CapturedLogs captured;
    LogInstallScope installed(captured.logs);
    const RuntimeVirtualTextureShape shape = bench.Shape(true);
    test::NFailAllocator memory(bench.graphs.allocator);
    PipelineCache poorCache(memory, bench.graphs.device);
    memory.FailOnAttempt(1);
    CHECK(bench.store.Open(poorCache, shape).Error() == ErrorCode::OutOfMemory);
    CHECK(captured.CountAll(LogLevel::Error) == 0);
    bench.graphs.device.SetPipelineFailure(true);
    CHECK(bench.store.Open(*bench.cache, shape).Error() == ErrorCode::DependencyFailed);
    bench.graphs.device.SetPipelineFailure(false);
    CHECK(bench.store.Open(*bench.cache, shape).Error() == ErrorCode::DependencyFailed);
    CHECK(captured.CountAll(LogLevel::Error) == 1);
    CHECK(bench.store.Open(*bench.cache, bench.Shape(false)).IsOk());
    // 캐시도 거절을 기억하므로 함께 비운다.
    bench.cache->Clear();
    bench.store.SetShaders(bench.shaders->set);
    CHECK(bench.store.Open(*bench.cache, shape).IsOk());
    const uint32 tiles[] = {0};
    CHECK(bench.Run(shape, tiles) == ErrorCode::None && bench.store.TakeFailures() == 0);
}

TEST(RuntimeVirtualTexturePageGpu_RejectsWrongInputs) {
    StoreBench bench(VirtualTextureContent::BaseColor);
    REQUIRE(bench.isReady);
    const RuntimeVirtualTextureShape shape = bench.Shape(true);
    RenderGraph graph(bench.graphs.Next());
    const auto targets = ChooseRuntimeVirtualTexturePageTargets(bench.graphs.device,
                                                                shape.values.content, shape.layout);
    CHECK(RuntimeVirtualTexturePageGpu::CreateTextures(graph, {}, targets).Error() ==
          ErrorCode::InvalidArgument);
    const auto grid = RuntimeVirtualTexturePageGrid::Make(bench.graphs.device.Caps().limits,
                                                          shape.layout.pool.PaddedTileSize(), 1);
    auto textures = RuntimeVirtualTexturePageGpu::CreateTextures(graph, grid, targets);
    REQUIRE(textures);
    const GraphTexture layers[] = {textures.Value().textures[0], textures.Value().textures[0]};
    const VirtualTexturePageTarget pages[2] = {};
    const auto store = [&](RuntimeVirtualTexturePageGpu& gpu, usize layerCount,
                           usize pageCount) noexcept {
        const VirtualTextureProduceContext context{graph,
                                                   bench.graphs.device,
                                                   shape.layout.pool,
                                                   Span<const GraphTexture>(layers, layerCount),
                                                   PoolColumns,
                                                   bench.graphs.frame};
        return gpu
            .AddStorePasses(*bench.cache, shape, context, textures.Value(),
                            Span<const VirtualTexturePageTarget>(pages, pageCount))
            .Error();
    };
    RuntimeVirtualTexturePageGpu closed(bench.graphs.allocator);
    CHECK(store(closed, 1, 1) == ErrorCode::NotReady);
    CHECK(store(bench.store, 1, 0) == ErrorCode::InvalidArgument);
    CHECK(store(bench.store, 1, 2) == ErrorCode::InvalidArgument);
    CHECK(store(bench.store, 2, 1) == ErrorCode::InvalidArgument);
    CHECK(graph.PassCount() == 0);
}

} // namespace runtime_virtual_texture_page_gpu_tests_file
