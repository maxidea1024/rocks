#include "../../RenderBase/Tests/RegistryShaderSet.h"
#include "../../RenderGraph/Tests/GraphTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Memory/SharedPtr.h>
#include <RenderBase/EngineShaderTypes.h>
#include <RenderBase/PipelineCache.h>
#include <RenderData/RenderVirtualTextureVolumeDesc.h>
#include <RenderData/SceneChangeList.h>
#include <RenderGraph/GraphPassAccesses.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/RenderScene.h>
#include <Renderer/RuntimeVirtualTextureGpu.h>
#include <Renderer/RuntimeVirtualTexturePageGrid.h>
#include <Renderer/SceneGpuFrame.h>
#include <RendererShaders/RendererShaderTypes.h>
#include <TestSupport/Test.h>

#include "CapturedLogs.h"

// 렌더러가 쓰는 런타임 가상 텍스처의 한 프레임을 시험한다(Docs/Design/VirtualTexture 6.7절). 기록
// 장치로 돌고, 페이지에는 물체 대신 삼각형 하나를 그린다. 머티리얼로 그린 색은 Sandbox self-test가
// 본다.
using namespace rocks;
using namespace rocks::render;
using renderer_test::CapturedLogs;

namespace runtime_virtual_texture_gpu_tests_file {

using Op = testing::RecordingDevice::Op;

constexpr RenderSceneId OneScene{1, 1, 0};
constexpr RenderSceneId OtherScene{1, 1, 1};
constexpr RenderVirtualTextureId Heights{AssetId{Guid{0x5647, 1}}};

TraceScopeName DrawName("RuntimeVirtualTextureGpuTests.Draw");

// 높이는 압축하지도 모으지도 않아 셰이더 없이 풀로 옮긴다.
RenderVirtualTextureVolumeDesc
VolumeOf(VirtualTextureContent content = VirtualTextureContent::WorldHeight) noexcept {
    RenderVirtualTextureVolumeDesc desc;
    desc.texture = Heights;
    desc.values.content = content;
    desc.values.tileSize = VirtualTextureTileSize::Texels64;
    desc.values.tileCountLog2 = 2;
    desc.localToWorld.scale = Vec3d(1000.0, 1000.0, 500.0);
    desc.order = 1;
    return desc;
}

struct Bench {
    Bench() noexcept {
        graphs.device.SetPixelFormatCaps(
            graphics::PixelFormatCaps::Sampled | graphics::PixelFormatCaps::Filterable |
            graphics::PixelFormatCaps::RenderTarget | graphics::PixelFormatCaps::Blendable |
            graphics::PixelFormatCaps::StorageWrite);
        graphics::DeviceCaps& caps = graphs.device.MutableCaps();
        caps.features.pixelStores = true;
        caps.features.independentBlend = true;
        caps.features.computeShaders = true;
        caps.features.textureRegionCopyReinterpret = true;
        caps.limits.textureSize2D = 16384;
        caps.limits.texelBufferElements = 1u << 27;
        RuntimeVirtualTextureSettings settings;
        settings.textures.poolSizeMegabytes = 1;
        textures.SetSettings(settings);
        isReady = registered && shaders.ready && textures.Open(shaders.set).IsOk();
    }

    ~Bench() {
        textures.Release(graphs.device, retired);
        CHECK(graphs.device.LiveReadbacks() == 0);
        cache.Clear();
        shaders.set.Retire();
    }

    static bool Register(shader::ShaderTypeRegistry& registry) noexcept {
        return registry.Register(EngineShaderTypes()) && registry.Register(RendererShaderTypes()) &&
               registry.RegisterVertexInputTypes(RendererVertexInputTypes()) && registry.Freeze();
    }

    static bool AddVolume(RenderScene& target,
                          const RenderVirtualTextureVolumeDesc& desc) noexcept {
        const RenderVirtualTextureVolumeAdd add{RenderVirtualTextureVolumeId{SlotHandle{0, 1}},
                                                desc};
        SceneChangeList changes;
        changes.virtualTextureVolumeAdds = Span<const RenderVirtualTextureVolumeAdd>(&add, 1);
        RenderVirtualTextureVolumeTable& volumes = target.VirtualTextureVolumes();
        if (!volumes.Reserve(changes)) {
            return false;
        }

        volumes.Apply(changes);
        volumes.Choose(true);
        return true;
    }

    SceneGpuFrame FrameOf(RenderGraph& graph) noexcept {
        return SceneGpuFrame{graphs.device, graphs.handles, graph,       cache,
                             shaders.set,   retired,        graphs.frame};
    }

    // 고른 페이지를 모두 그려 풀에 넣는다. RendererGpu가 하는 것과 순서가 같다.
    Result<void> DrawPaints(const SceneGpuFrame& frame) noexcept {
        for (const RuntimeVirtualTexturePaint& paint : textures.Paints()) {
            painted += paint.pages.Size();
            const RuntimeVirtualTextureShape& shape = paint.surface->shape;
            const auto grid = RuntimeVirtualTexturePageGrid::Make(
                frame.device.Caps().limits, shape.layout.pool.PaddedTileSize(),
                static_cast<uint32>(paint.pages.Size()));
            auto drawn = RuntimeVirtualTexturePageGpu::CreateTextures(
                frame.graph, grid,
                ChooseRuntimeVirtualTexturePageTargets(frame.device, shape.values.content,
                                                       shape.layout));
            if (!drawn) {
                return Result<void>::Failure(drawn.Error());
            }

            GraphPassAccesses accesses(frame.graph);
            drawn.Value().Declare(accesses, true);
            auto pass = frame.graph.AddPass(
                DrawName, GraphPassKind::Raster, GraphPassFlags::None, accesses,
                [](GraphPassContext& context) noexcept { context.Commands().Draw(3); });
            if (!pass) {
                return Result<void>::Failure(pass.Error());
            }

            if (auto stored = textures.AddStorePasses(frame, paint, drawn.Value(), paint.pages);
                !stored) {
                return stored;
            }
        }

        return Result<void>::Success();
    }

    // 장면 하나의 프레임이다. 그래프까지 성공했는지를 돌려준다. fails면 장면의 뒤쪽 pass가 실패한
    // 것처럼 한다.
    bool Frame(bool canDraw = true, bool fails = false) noexcept {
        painted = 0;
        RenderGraph graph(graphs.Next());
        const SceneGpuFrame frame = FrameOf(graph);
        Result<void> drawn = textures.Update(frame, scene, canDraw);
        if (drawn) {
            drawn = DrawPaints(frame);
        }

        if (!drawn || fails) {
            textures.Fail();
        }

        const bool executed = graph.Execute().IsOk();
        textures.Complete(executed);
        return drawn.IsOk() && executed && graphs.device.ValidationErrorCount() == 0;
    }

    VirtualTextureId Visible(const RenderSceneId& id = OneScene) const noexcept {
        return textures.Textures().Visible(id, Heights);
    }

    testing::GraphBench graphs;
    shader::ShaderTypeRegistry registry{graphs.allocator};
    bool registered = Register(registry);
    testing::RegistryShaderSet shaders{graphs.allocator, graphs.device, registry};
    PipelineCache cache{graphs.allocator, graphs.device};
    Array<RenderHandle> retired{graphs.allocator};
    RenderScene scene{graphs.allocator, OneScene};
    RuntimeVirtualTextureGpu textures{graphs.allocator};
    usize painted = 0;
    bool isReady = false;
};

} // namespace runtime_virtual_texture_gpu_tests_file

using namespace runtime_virtual_texture_gpu_tests_file;

TEST(RuntimeVirtualTextureGpu_PaintsTheLockedPageThenShowsIt) {
    Bench bench;
    REQUIRE(bench.isReady && bench.Frame());
    CHECK(bench.painted == 0 && bench.textures.Pages().PoolCount() == 0);
    REQUIRE(Bench::AddVolume(bench.scene, VolumeOf()));
    REQUIRE(bench.Frame());
    CHECK(bench.painted == 1 && bench.Visible().IsNull());
    CHECK(bench.graphs.device.TextureRegionCopies().Size() == 1);
    // 그린 것이 다음 프레임부터 보인다. 끝낸 뒤에는 그릴 것이 남지 않는다.
    CHECK(bench.textures.Paints().IsEmpty());
    REQUIRE(bench.Frame());
    CHECK(bench.painted == 0 && !bench.Visible().IsNull());
    CHECK(bench.scene.VirtualTextureVolumes().FindDrawable(Heights) != nullptr);
}

// 장면이 뒤에서 실패하면 그래프가 돌았어도 그린 페이지를 믿지 않는다.
TEST(RuntimeVirtualTextureGpu_DrawsAgainAfterTheSceneFails) {
    Bench bench;
    REQUIRE((bench.isReady && Bench::AddVolume(bench.scene, VolumeOf())));
    (void)bench.Frame(true, true);
    CHECK(bench.painted == 1);
    REQUIRE(bench.Frame());
    CHECK(bench.painted == 1 && bench.Visible().IsNull());
    REQUIRE(bench.Frame());
    CHECK(bench.painted == 0 && !bench.Visible().IsNull());
}

TEST(RuntimeVirtualTextureGpu_WaitsUntilTheSceneCanDraw) {
    Bench bench;
    REQUIRE((bench.isReady && Bench::AddVolume(bench.scene, VolumeOf())));
    REQUIRE((bench.Frame(false) && bench.Frame(false)));
    CHECK(bench.painted == 0 && bench.textures.Textures().Exists(OneScene, Heights));
    // 만들기는 했으므로 그림이 없는 것으로 보지 않는다.
    CHECK(bench.scene.VirtualTextureVolumes().FindDrawable(Heights) != nullptr);
    REQUIRE(bench.Frame());
    CHECK(bench.painted == 1);
}

// 장치나 셰이더가 모자라면 있던 것을 없애고 미리 부르기를 실패로 끝낸다.
TEST(RuntimeVirtualTextureGpu_NeedsTheDeviceFeatures) {
    Bench bench;
    REQUIRE((bench.isReady && Bench::AddVolume(bench.scene, VolumeOf()) && bench.Frame() &&
             bench.Frame()));
    CHECK(bench.textures.IsSupported(bench.graphs.device) && !bench.Visible().IsNull());
    graphics::DeviceFeatures& features = bench.graphs.device.MutableCaps().features;
    for (bool* const feature :
         {&features.pixelStores, &features.independentBlend, &features.computeShaders}) {
        *feature = false;
        CHECK(!bench.textures.IsSupported(bench.graphs.device));
        *feature = true;
    }

    features.pixelStores = false;
    auto state = SharedPtr<VirtualTexturePreload>::TryMake(bench.graphs.allocator);
    REQUIRE(state.IsOk());
    auto source =
        SharedPtr<VirtualTexturePreloadSource>::TryMake(bench.graphs.allocator, state.Value());
    REQUIRE(source.IsOk());
    REQUIRE(bench.scene.PendingVirtualTexturePreloads()
                .TryPushBack(
                    VirtualTexturePreloadRequest{Heights, Box<double>(), 0, Move(source.Value())})
                .IsOk());
    REQUIRE(bench.Frame());
    CHECK(!bench.textures.Textures().Exists(OneScene, Heights));
    CHECK(bench.scene.PendingVirtualTexturePreloads().IsEmpty());
    CHECK(state.Value()->Error() == ErrorCode::Unsupported);
    // 끈 것은 만들지 못한 것과 다르다. 물체를 되돌리는 일은 Renderer가 한다.
    CHECK(bench.scene.VirtualTextureVolumes().FindDrawable(Heights) != nullptr);

    features.pixelStores = true;
    REQUIRE((bench.Frame() && bench.Frame()));
    CHECK(!bench.Visible().IsNull());
    bench.textures.Release(bench.graphs.device, bench.retired);
    CHECK(!bench.textures.IsSupported(bench.graphs.device));
}

// 압축 셰이더가 없는 옛 쿠킹이면 그 가상 텍스처만 만들지 못하고, 볼륨 표가 그것을 안다.
TEST(RuntimeVirtualTextureGpu_MarksTexturesItCannotMake) {
    Bench bench;
    CapturedLogs captured;
    LogInstallScope installed(captured.logs);
    REQUIRE((bench.isReady &&
             Bench::AddVolume(bench.scene, VolumeOf(VirtualTextureContent::BaseColor))));
    REQUIRE((bench.Frame() && bench.Frame()));
    CHECK(bench.painted == 0 && !bench.textures.Textures().Exists(OneScene, Heights));
    CHECK(bench.scene.VirtualTextureVolumes().FindDrawable(Heights) == nullptr);
    CHECK(bench.scene.VirtualTextureVolumes().FindActive(Heights) != nullptr);
    // 까닭을 아는 쪽과 결과를 아는 쪽이 한 번씩 알린다.
    CHECK(captured.CountAll(LogLevel::Error) == 2);
}

// 두 장면이 그래프 하나를 함께 쓴다. 하나를 없애도 다른 것은 남는다.
TEST(RuntimeVirtualTextureGpu_SharesAFrameBetweenScenes) {
    Bench bench;
    RenderScene other(bench.graphs.allocator, OtherScene);
    REQUIRE((bench.isReady && Bench::AddVolume(bench.scene, VolumeOf()) &&
             Bench::AddVolume(other, VolumeOf())));
    for (uint32 step = 0; step < 2; ++step) {
        RenderGraph graph(bench.graphs.Next());
        const SceneGpuFrame frame = bench.FrameOf(graph);
        for (RenderScene* const scene : {&bench.scene, &other}) {
            REQUIRE(bench.textures.Update(frame, *scene, true).IsOk());
            CHECK(bench.textures.Paints().Size() == (step == 0 ? 1u : 0u));
            for (const RuntimeVirtualTexturePaint& paint : bench.textures.Paints()) {
                CHECK(paint.surface->scene == scene->Id());
            }

            REQUIRE(bench.DrawPaints(frame).IsOk());
        }

        REQUIRE(graph.Execute().IsOk());
        bench.textures.Complete(true);
    }

    CHECK(!bench.Visible(OneScene).IsNull() && !bench.Visible(OtherScene).IsNull());
    CHECK(bench.textures.Pages().PoolCount() == 1);
    bench.textures.RemoveScene(bench.graphs.device, OtherScene, bench.retired);
    CHECK(!bench.Visible(OneScene).IsNull() && bench.Visible(OtherScene).IsNull());
    REQUIRE(bench.Frame());
    CHECK(bench.painted == 0 && !bench.Visible(OneScene).IsNull());
}
