#include "../../RenderBase/Tests/UtilityShaderLayout.h"
#include "../../RenderBase/Tests/RegistryShaderSet.h"
#include "GraphTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <RenderBase/EngineShaderTypes.h>
#include <RenderBase/PipelineCache.h>
#include <RenderGraph/GenerateMipsPass.h>
#include <ShaderCore/ShaderTypeRegistry.h>
#include <TestSupport/Test.h>

// 그래프 안의 mip 생성 시험이다(Docs/Design/RenderTargetTexture 5.4절, 10절 RT4). 픽셀 값은
// Sandbox self test(UtilityPassSelfTest.cpp)가 본다.
using namespace rocks;
namespace generate_mips_pass_tests_file {

using namespace rocks::render;
using namespace rocks::render::testing;
using graphics::PixelFormat;
using graphics::ResourceAccess;
using graphics::TextureDimension;
using graphics::TextureUsage;
using Op = RecordingDevice::Op;

namespace {

TraceScopeName WriteName("GenerateMips.Write");
TraceScopeName ReadName("GenerateMips.Read");

constexpr uint32 Side = 8;
constexpr uint32 Mips = 4;

struct MipBench : GraphBench {
    MipBench() noexcept : registry(allocator) {
        device.SetPixelFormatCaps(
            graphics::PixelFormatCaps::Sampled | graphics::PixelFormatCaps::RenderTarget |
            graphics::PixelFormatCaps::StorageWrite | graphics::PixelFormatCaps::Texture3D |
            graphics::PixelFormatCaps::TextureCube);
        if (!registry.Register(EngineShaderTypes()) || !registry.Freeze()) {
            return;
        }

        auto made = UniquePtr<RegistryShaderSet>::TryMake(allocator, allocator, device, registry,
                                                          &FillUtilityLayout);
        auto pipelines = UniquePtr<PipelineCache>::TryMake(allocator, allocator, device);
        if (made && pipelines) {
            shaders = Move(made.Value());
            cache = Move(pipelines.Value());
            ready = shaders->ready;
        }
    }

    ~MipBench() noexcept {
        if (cache) {
            cache->Clear();
        }

        if (shaders) {
            shaders->set.Retire();
        }
    }

    static graphics::TextureDesc Desc(TextureDimension dimension, TextureUsage usage) noexcept {
        graphics::TextureDesc desc = TargetDesc(Side, Mips);
        desc.dimension = dimension;
        desc.depth = dimension == TextureDimension::Texture3D ? Side : 1u;
        desc.arraySize = dimension == TextureDimension::Texture2DArray ? 2u : 1u;
        desc.format = PixelFormat::RGBA16Float;
        desc.usage = usage;
        return desc;
    }

    shader::ShaderTypeRegistry registry;
    UniquePtr<RegistryShaderSet> shaders;
    UniquePtr<PipelineCache> cache;
    bool ready = false;
};

} // namespace

// compute 경로는 mip마다 dispatch 하나이고, 앞 mip을 읽는 전이가 끼어든다. 끝나면 셰이더가 읽는
// 상태다.
TEST(RenderGraph_GenerateMipsCompute) {
    MipBench bench;
    REQUIRE(bench.ready);
    const graphics::TextureDesc desc = MipBench::Desc(
        TextureDimension::Texture2D, TextureUsage::RenderTarget | TextureUsage::Storage);
    const RenderHandle handle = bench.ExternalTexture(desc);
    RenderGraph graph(bench.Next());
    auto texture = graph.ImportTexture(handle, "Target", RenderTargetImportOptions(desc));
    REQUIRE(texture);
    REQUIRE(AddGenerateMipsPass(graph, bench.device, bench.shaders->set, *bench.cache,
                                texture.Value(), desc));
    CHECK(graph.PassCount() == Mips - 1);
    REQUIRE(graph.Execute());
    CHECK(graph.Stats().culledPasses == 0 && graph.Stats().validationErrors == 0);
    CHECK(bench.Count(Op::Dispatch) == Mips - 1 && bench.Count(Op::SetWritableTexture) == Mips - 1);
    CHECK(bench.Count(Op::CreateComputePipeline) == 1);
    // 마지막 mip은 읽는 pass가 없어 그래프 끝에서 바뀐다.
    bool isReadable = false;
    for (const GraphTransitionRecord& record : graph.Transitions()) {
        isReadable = isReadable ||
                     (record.pass == GraphIndexNone &&
                      record.after == (ResourceAccess::SrvGraphics | ResourceAccess::SrvCompute));
    }

    CHECK(isReadable);
    CHECK(bench.device.ValidationErrorCount() == 0);
}

// raster 경로는 mip과 층마다 pass 하나다: 2D 3, 배열 2 × 3, cube 6 × 3, 3D 깊이 4 + 2 + 1.
TEST(RenderGraph_GenerateMipsRaster) {
    struct Row {
        TextureDimension dimension;
        uint32 passes;
    };
    const Row rows[] = {{TextureDimension::Texture2D, 3},
                        {TextureDimension::Texture2DArray, 6},
                        {TextureDimension::TextureCube, 18},
                        {TextureDimension::Texture3D, 7}};
    for (const Row& row : rows) {
        MipBench bench;
        REQUIRE(bench.ready);
        const graphics::TextureDesc desc =
            MipBench::Desc(row.dimension, TextureUsage::RenderTarget);
        const RenderHandle handle = bench.ExternalTexture(desc);
        RenderGraph graph(bench.Next());
        auto texture = graph.ImportTexture(handle, "Target", RenderTargetImportOptions(desc));
        REQUIRE(texture);
        REQUIRE(AddGenerateMipsPass(graph, bench.device, bench.shaders->set, *bench.cache,
                                    texture.Value(), desc, MipGenerationFilter::Nearest));
        REQUIRE(graph.Execute());
        CHECK(graph.PassCount() == row.passes && graph.Stats().culledPasses == 0);
        CHECK(bench.Count(Op::Draw) == row.passes && bench.Count(Op::Dispatch) == 0);
        CHECK(bench.device.ValidationErrorCount() == 0);
    }
}

// 같은 그래프의 뒤 pass가 새 mip을 읽는다: 어느 경로든 모든 mip이 읽기로 바뀐 뒤에 그린다.
TEST(RenderGraph_GenerateMipsThenRead) {
    for (const TextureUsage usage :
         {TextureUsage::RenderTarget, TextureUsage::RenderTarget | TextureUsage::Storage}) {
        MipBench bench;
        REQUIRE(bench.ready);
        const graphics::TextureDesc desc = MipBench::Desc(TextureDimension::Texture2D, usage);
        const RenderHandle handle = bench.ExternalTexture(desc);
        RenderGraph graph(bench.Next());
        auto texture = graph.ImportTexture(handle, "Target", RenderTargetImportOptions(desc));
        REQUIRE(texture);
        REQUIRE(AddGenerateMipsPass(graph, bench.device, bench.shaders->set, *bench.cache,
                                    texture.Value(), desc));
        // 읽는 쪽은 쓰는 쪽을 모르고 따로 import한다.
        auto read = graph.ImportTexture(handle, "Reader", RenderTargetImportOptions(desc));
        auto output = graph.CreateTexture(TargetDesc(), "Output");
        REQUIRE(read && output);
        GraphPassAccesses accesses(graph);
        accesses.Texture(read.Value(), ResourceAccess::SrvGraphics).RenderTarget(output.Value());
        const GraphTexture sampled = read.Value();
        REQUIRE(graph.AddPass(ReadName, GraphPassKind::Raster, GraphPassFlags::HasSideEffects,
                              accesses, [sampled](GraphPassContext& pass) noexcept {
                                  pass.Commands().SetTexture(graphics::ShaderStage::Pixel, 0,
                                                             pass.Texture(sampled));
                                  pass.Commands().Draw(3);
                              }));
        REQUIRE(graph.Execute());
        CHECK(graph.Stats().culledPasses == 0 && graph.Stats().validationErrors == 0);
        // 장치는 mip마다 상태를 보고, 읽기가 아닌 mip을 샘플링하면 검증 오류로 센다.
        CHECK(bench.device.ValidationErrorCount() == 0);
    }
}

// 그래프가 만든 텍스처에도 쓴다. 읽는 pass가 없으면 쓰기와 mip이 모두 지워진다.
TEST(RenderGraph_GenerateMipsOnGraphTexture) {
    for (const bool isRead : {true, false}) {
        for (const TextureUsage usage :
             {TextureUsage::RenderTarget, TextureUsage::RenderTarget | TextureUsage::Storage}) {
            MipBench bench;
            REQUIRE(bench.ready);
            const graphics::TextureDesc desc = MipBench::Desc(TextureDimension::Texture2D, usage);
            RenderGraph graph(bench.Next());
            auto texture = graph.CreateTexture(desc, "Transient");
            auto output = graph.CreateTexture(TargetDesc(), "Output");
            REQUIRE(texture && output);
            GraphPassAccesses write(graph);
            write.RenderTarget(texture.Value());
            REQUIRE(
                graph.AddPass(WriteName, GraphPassKind::Raster, GraphPassFlags::None, write,
                              [](GraphPassContext& pass) noexcept { pass.Commands().Draw(3); }));
            REQUIRE(AddGenerateMipsPass(graph, bench.device, bench.shaders->set, *bench.cache,
                                        texture.Value(), desc));
            if (isRead) {
                GraphPassAccesses read(graph);
                read.Texture(texture.Value(), ResourceAccess::SrvGraphics)
                    .RenderTarget(output.Value());
                const GraphTexture sampled = texture.Value();
                REQUIRE(graph.AddPass(ReadName, GraphPassKind::Raster,
                                      GraphPassFlags::HasSideEffects, read,
                                      [sampled](GraphPassContext& pass) noexcept {
                                          pass.Commands().SetTexture(graphics::ShaderStage::Pixel,
                                                                     0, pass.Texture(sampled));
                                          pass.Commands().Draw(3);
                                      }));
            }

            REQUIRE(graph.Execute());
            CHECK(graph.Stats().culledPasses == (isRead ? 0u : Mips));
            CHECK(graph.Stats().validationErrors == 0 && bench.device.ValidationErrorCount() == 0);
        }
    }
}

// 만들 수 없으면 까닭을 주고 그래프는 그대로 쓸 수 있다.
TEST(RenderGraph_GenerateMipsRefuses) {
    MipBench bench;
    REQUIRE(bench.ready);
    graphics::TextureDesc desc =
        MipBench::Desc(TextureDimension::Texture2D, TextureUsage::RenderTarget);
    const RenderHandle handle = bench.ExternalTexture(desc);
    RenderGraph graph(bench.Next());
    auto texture = graph.ImportTexture(handle, "Target", RenderTargetImportOptions(desc));
    REQUIRE(texture);
    const auto add = [&](const graphics::TextureDesc& shape) noexcept {
        return AddGenerateMipsPass(graph, bench.device, bench.shaders->set, *bench.cache,
                                   texture.Value(), shape)
            .Error();
    };
    graphics::TextureDesc single = desc;
    single.mipLevels = 1;
    CHECK(add(single) == ErrorCode::InvalidArgument);
    graphics::TextureDesc sampled = desc;
    sampled.usage = TextureUsage::Sampled;
    CHECK(add(sampled) == ErrorCode::Unsupported);
    CHECK(AddGenerateMipsPass(graph, bench.device, bench.shaders->set, *bench.cache,
                              texture.Value(), desc, MipGenerationFilter::Average,
                              MipGenerationPath::Compute)
              .Error() == ErrorCode::Unsupported);
    CHECK(graph.PassCount() == 0 && graph.Stats().validationErrors == 0);
    CHECK(add(desc) == ErrorCode::None);
    REQUIRE(graph.Execute());
}

} // namespace generate_mips_pass_tests_file
