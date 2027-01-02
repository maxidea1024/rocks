#include "../../RenderGraph/Tests/GraphTestSupport.h"
#include "../Private/RendererMaterialDraw.h"

#include <Core/Containers/Array.h>
#include <Core/Text/StringView.h>
#include <Graphics/Device.h>
#include <GraphicsTypes/PixelFormat.h>
#include <GraphicsTypes/TextureDimension.h>
#include <MaterialSchema/MaterialTextureKind.h>
#include <RenderGraph/RenderGraph.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 머티리얼 텍스처 자리에 묶을 텍스처의 검사 시험이다(Docs/Design/Renderer 21.13.1절). 거절한
// 텍스처를 기본 텍스처로 바꾸는 것은 RendererGpu이고 Sandbox self-test가 그 handle을 본다.
using namespace rocks;
namespace material_texture_import_tests_file {

namespace {

using graphics::TextureDimension;
using material::MaterialTextureKind;
using render::testing::GraphBench;

constexpr usize MaxTestSlices = 6;
constexpr usize Rgba8Bytes = 4;

TraceScopeName passName("Test.ReadTextures");

graphics::TextureDesc SmallTexture(TextureDimension dimension) noexcept {
    graphics::TextureDesc desc;
    desc.dimension = dimension;
    desc.width = 1;
    desc.height = 1;
    desc.format = graphics::PixelFormat::RGBA8Unorm;
    return desc;
}

// desc의 장치 텍스처를 만들어 렌더 handle에 잇는다(초기 픽셀은 sampled 텍스처만 받는다).
render::RenderHandle Bound(GraphBench& bench, const graphics::TextureDesc& desc) noexcept {
    const uint8 pixels[MaxTestSlices * Rgba8Bytes] = {};
    const usize bytes = desc.usage == graphics::TextureUsage::Sampled
                            ? graphics::TextureSliceCount(desc) * Rgba8Bytes
                            : 0;
    auto created = bench.device.CreateTexture(desc, Span<const uint8>(pixels, bytes));
    auto reserved = bench.handles.Reserve(render::RenderResourceKind::Texture);
    if (!created || !reserved || !bench.handles.BindTexture(reserved.Value(), created.Value())) {
        return render::RenderHandle{};
    }

    return reserved.Value();
}

} // namespace

// 차원이 같은 텍스처만 받고, 같은 텍스처를 여러 자리가 물어도 import는 한 번이다.
TEST(MaterialTextureImport_DimensionMustMatchTheShaderKind) {
    GraphBench bench;
    render::RenderGraph graph(bench.Next());
    render::ImportedTextures imported(bench.allocator);
    const render::RenderHandle flat = Bound(bench, SmallTexture(TextureDimension::Texture2D));
    const render::RenderHandle cube = Bound(bench, SmallTexture(TextureDimension::TextureCube));
    REQUIRE(!flat.IsNull() && !cube.IsNull());
    const auto import = [&](render::RenderHandle handle, MaterialTextureKind kind) noexcept {
        return render::ImportTextureForMaterial(bench.device, bench.handles, graph, imported,
                                                handle, kind);
    };

    auto flatAs2D = import(flat, MaterialTextureKind::Texture2D);
    auto flatAsCube = import(flat, MaterialTextureKind::TextureCube);
    auto cubeAsCube = import(cube, MaterialTextureKind::TextureCube);
    auto cubeAs2D = import(cube, MaterialTextureKind::Texture2D);
    REQUIRE(flatAs2D && flatAsCube && cubeAsCube && cubeAs2D);
    CHECK(flatAs2D.Value().rejected == nullptr && cubeAsCube.Value().rejected == nullptr);
    REQUIRE(flatAsCube.Value().rejected != nullptr && cubeAs2D.Value().rejected != nullptr);
    CHECK(StringView(flatAsCube.Value().rejected)
              .Contains("dimension", StringComparison::CaseSensitive));
    CHECK(imported.Size() == 2);
    // 거절은 그 자리의 일이다. 같은 텍스처가 맞는 자리에서는 그대로 쓰인다.
    auto again = import(flat, MaterialTextureKind::Texture2D);
    REQUIRE(again);
    CHECK(again.Value().rejected == nullptr && again.Value().texture == flatAs2D.Value().texture &&
          imported.Size() == 2);
}

// 차원이 맞아도 표본이 여럿이거나, 정수 형식이거나, 비교 샘플러를 가진 텍스처는 묶지 않는다.
TEST(MaterialTextureImport_RejectsTexturesTheSamplerCannotRead) {
    GraphBench bench;
    render::RenderGraph graph(bench.Next());
    render::ImportedTextures imported(bench.allocator);
    graphics::TextureDesc multisampled = SmallTexture(TextureDimension::Texture2D);
    multisampled.usage = graphics::TextureUsage::RenderTarget;
    multisampled.sampleCount = 4;
    graphics::TextureDesc integer = SmallTexture(TextureDimension::Texture2D);
    integer.format = graphics::PixelFormat::R32Uint;
    graphics::TextureDesc compared = SmallTexture(TextureDimension::Texture2D);
    compared.format = graphics::PixelFormat::D32Float;
    compared.usage = graphics::TextureUsage::DepthStencil;
    compared.sampler.comparison = true;

    const graphics::TextureDesc descs[] = {multisampled, integer, compared};
    const char* reasons[] = {"multisampled", "float", "comparison"};
    static_assert(sizeof(descs) / sizeof(descs[0]) == sizeof(reasons) / sizeof(reasons[0]));
    for (usize index = 0; index < sizeof(descs) / sizeof(descs[0]); ++index) {
        const render::RenderHandle handle = Bound(bench, descs[index]);
        REQUIRE(!handle.IsNull());
        auto found = render::ImportTextureForMaterial(bench.device, bench.handles, graph, imported,
                                                      handle, MaterialTextureKind::Texture2D);
        REQUIRE(found);
        REQUIRE(found.Value().rejected != nullptr);
        CHECK(StringView(found.Value().rejected)
                  .Contains(reasons[index], StringComparison::CaseSensitive));
    }
}

// 준비되지 않은 handle은 거절이 아니라 오류다(기본 텍스처로 바꾸지 않는다).
TEST(MaterialTextureImport_PendingHandleIsAnError) {
    GraphBench bench;
    render::RenderGraph graph(bench.Next());
    render::ImportedTextures imported(bench.allocator);
    auto reserved = bench.handles.Reserve(render::RenderResourceKind::Texture);
    REQUIRE(reserved);
    auto found = render::ImportTextureForMaterial(bench.device, bench.handles, graph, imported,
                                                  reserved.Value(), MaterialTextureKind::Texture2D);
    CHECK(!found && found.Error() == ErrorCode::NotFound);
    CHECK(imported.Size() == 0);
}

// 많이 들여도 줄은 들인 순서이고, 다시 물으면 같은 텍스처다. 그래프가 다르면 새 목록이라 다시
// 들인다.
TEST(MaterialTextureImport_ManyTexturesKeepTheirRows) {
    constexpr usize Count = 100;
    GraphBench bench;
    render::RenderHandle handles[Count];
    for (render::RenderHandle& handle : handles) {
        handle = Bound(bench, SmallTexture(TextureDimension::Texture2D));
        REQUIRE(!handle.IsNull());
    }

    for (uint32 round = 0; round < 2; ++round) {
        render::RenderGraph graph(bench.Next());
        render::ImportedTextures imported(bench.allocator);
        render::GraphTexture textures[Count];
        for (usize index = 0; index < Count; ++index) {
            CHECK(imported.Find(handles[index]) == nullptr);
            auto texture = render::ImportTextureOnce(bench.device, bench.handles, graph, imported,
                                                     handles[index]);
            REQUIRE(texture);
            textures[index] = texture.Value();
        }

        for (usize index = Count; index > 0; --index) {
            auto again = render::ImportTextureOnce(bench.device, bench.handles, graph, imported,
                                                   handles[index - 1]);
            REQUIRE(again);
            CHECK(again.Value() == textures[index - 1]);
            CHECK(imported[index - 1].handle == handles[index - 1]);
        }

        CHECK(imported.Size() == Count);
    }
}

// 메모리가 모자라 넣지 못한 줄은 목록에도 색인에도 남지 않는다.
TEST(MaterialTextureImport_FailedRowLeavesNothing) {
    GraphBench bench;
    constexpr usize MostAllocations = 16;
    bool finished = false;
    uint32 failures = 0;
    for (usize attempt = 1; attempt <= MostAllocations && !finished; ++attempt) {
        test::NFailAllocator memory(bench.allocator);
        render::ImportedTextures imported(memory);
        render::ImportedTexture row;
        row.handle = render::RenderHandle{SlotHandle{3, 1}};
        memory.FailOnAttempt(attempt);
        finished = imported.Add(row).IsOk();
        memory.DisableFailure();
        if (!finished) {
            ++failures;
            CHECK(imported.Size() == 0 && imported.Find(row.handle) == nullptr);
            REQUIRE(imported.Add(row));
        }

        CHECK(imported.Size() == 1 && imported.Find(row.handle) != nullptr);
        // 세대가 다르면 다른 텍스처다.
        CHECK(imported.Find(render::RenderHandle{SlotHandle{3, 2}}) == nullptr);
    }

    CHECK(finished && failures >= 2);
}

// 스트리밍이 장치 텍스처를 바꾸면 같은 칸에 세대가 다른 handle이 온다. 다음 그래프의 pass는 새
// 텍스처를 받고, 앞 그래프의 것을 쓰지 않는다.
TEST(MaterialTextureImport_NextGraphReadsTheReplacement) {
    GraphBench bench;
    render::RenderHandle handles[2];
    graphics::TextureHandle expected[2];
    graphics::TextureHandle seen[2];
    for (usize round = 0; round < 2; ++round) {
        handles[round] = Bound(bench, SmallTexture(TextureDimension::Texture2D));
        REQUIRE(!handles[round].IsNull());
        expected[round] = bench.DeviceTexture(handles[round]);
        // 그래프가 사라져야 빌린 텍스처가 풀려 칸이 다음 것에 쓰인다.
        {
            render::RenderGraph graph(bench.Next());
            render::ImportedTextures imported(bench.allocator);
            render::DeclaredTextures declared(bench.allocator);
            auto texture = render::ImportTextureOnce(bench.device, bench.handles, graph, imported,
                                                     handles[round]);
            REQUIRE(texture);
            render::GraphPassAccesses accesses(graph);
            auto isNew = declared.Add(texture.Value());
            REQUIRE((isNew && isNew.Value()));
            accesses.Texture(texture.Value(), graphics::ResourceAccess::SrvCompute);
            REQUIRE(graph.AddPass(
                passName, render::GraphPassKind::Compute, render::GraphPassFlags::HasSideEffects,
                accesses,
                [out = &seen[round], read = texture.Value()](
                    render::GraphPassContext& pass) noexcept { *out = pass.Texture(read); }));
            REQUIRE(graph.Execute());
        }

        CHECK(!bench.RetireHandle(handles[round]));
        REQUIRE(bench.handles.Remove(handles[round]));
    }

    CHECK(handles[0].slot.index == handles[1].slot.index && !(handles[0] == handles[1]));
    CHECK(!(expected[0] == expected[1]));
    CHECK((seen[0] == expected[0] && seen[1] == expected[1]));
}

// 두 pass를 번갈아 기록하고 그 앞에 기록하다 버린 pass가 있어도, 실행할 때 저마다 모든 텍스처를
// 읽는다. 선언이 빠진 pass는 그래프가 빈 handle을 준다.
TEST(DeclaredTextures_InterleavedPassesReadEverything) {
    constexpr usize TextureCount = 70;
    constexpr usize PassCount = 2;
    struct Reads {
        render::GraphTexture textures[TextureCount];
        uint32 found[PassCount] = {};
    };

    GraphBench bench;
    Reads reads;
    render::RenderGraph graph(bench.Next());
    render::ImportedTextures imported(bench.allocator);
    render::GraphPassAccesses abandoned(graph);
    render::GraphPassAccesses first(graph);
    render::GraphPassAccesses second(graph);
    render::GraphPassAccesses* const accesses[] = {&abandoned, &first, &second};
    render::DeclaredTextures declared[] = {render::DeclaredTextures(bench.allocator),
                                           render::DeclaredTextures(bench.allocator),
                                           render::DeclaredTextures(bench.allocator)};
    for (render::GraphTexture& texture : reads.textures) {
        const render::RenderHandle handle = Bound(bench, SmallTexture(TextureDimension::Texture2D));
        REQUIRE(!handle.IsNull());
        auto added =
            render::ImportTextureOnce(bench.device, bench.handles, graph, imported, handle);
        REQUIRE(added);
        texture = added.Value();
        // 묶음 둘이 같은 텍스처를 쓰듯 두 번씩 묻는다. 선언은 한 번이다.
        for (usize ask = 0; ask < 2; ++ask) {
            for (usize pass = 0; pass <= PassCount; ++pass) {
                auto isNew = declared[pass].Add(texture);
                REQUIRE(isNew);
                CHECK(isNew.Value() == (ask == 0));
                if (isNew.Value()) {
                    accesses[pass]->Texture(texture, graphics::ResourceAccess::SrvCompute);
                }
            }
        }
    }

    for (usize pass = 0; pass < PassCount; ++pass) {
        REQUIRE(graph.AddPass(
            passName, render::GraphPassKind::Compute, render::GraphPassFlags::HasSideEffects,
            *accesses[pass + 1], [&reads, pass](render::GraphPassContext& context) noexcept {
                for (const render::GraphTexture texture : reads.textures) {
                    reads.found[pass] +=
                        context.Texture(texture) == graphics::TextureHandle{} ? 0u : 1u;
                }
            }));
    }

    REQUIRE(graph.Execute());
    CHECK((reads.found[0] == TextureCount && reads.found[1] == TextureCount));
}

// 집합은 텍스처마다 처음 한 번만 새것이라고 하고, 집합끼리 섞이지 않는다.
TEST(DeclaredTextures_EachTextureIsNewOnce) {
    GraphBench bench;
    render::DeclaredTextures first(bench.allocator);
    render::DeclaredTextures second(bench.allocator);
    const auto isNew = [](render::DeclaredTextures& declared, uint32 index) noexcept {
        auto added = declared.Add(render::GraphTexture{index, 1});
        return added.IsOk() && added.Value();
    };
    // 번호가 word의 경계에 있거나 훨씬 커도 이웃과 섞이지 않는다.
    constexpr uint32 Indices[] = {0, 1, 63, 64, 65, 127, 128, 5000};
    for (const uint32 index : Indices) {
        CHECK(isNew(first, index));
        CHECK(isNew(second, index));
        CHECK(!isNew(first, index));
    }

    for (const uint32 index : Indices) {
        CHECK((!isNew(first, index) && !isNew(second, index)));
    }

    CHECK(isNew(first, 66) && isNew(first, 4999) && isNew(second, 66));
    // 빈 텍스처는 담지 않는다. 선언은 늘 그래프로 가서 그래프가 오류로 알린다.
    CHECK(first.Add(render::GraphTexture{}).Value() && first.Add(render::GraphTexture{}).Value());
}

// 메모리가 모자라면 담지 않으므로, 다음에 다시 새것으로 보인다.
TEST(DeclaredTextures_FailedGrowthKeepsTheSet) {
    GraphBench bench;
    test::NFailAllocator memory(bench.allocator);
    render::DeclaredTextures declared(memory);
    REQUIRE(declared.Add(render::GraphTexture{3, 1}));
    memory.FailOnAttempt(1);
    CHECK(declared.Add(render::GraphTexture{9000, 1}).Error() == ErrorCode::OutOfMemory);
    memory.DisableFailure();
    auto again = declared.Add(render::GraphTexture{9000, 1});
    REQUIRE(again);
    CHECK(again.Value() && !declared.Add(render::GraphTexture{3, 1}).Value());
}

} // namespace material_texture_import_tests_file
