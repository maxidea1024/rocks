#include "../../RenderBase/Tests/RegistryShaderSet.h"
#include "../../RenderGraph/Tests/GraphTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Quaternion.h>
#include <RenderBase/EngineShaderTypes.h>
#include <RenderBase/PipelineCache.h>
#include <RenderData/RenderVirtualTextureVolumeDesc.h>
#include <RenderData/SceneChangeList.h>
#include <RenderGraph/GraphPassAccesses.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/RenderVirtualTextureVolumeTable.h>
#include <Renderer/RuntimeVirtualTextures.h>
#include <Renderer/SceneGpuFrame.h>
#include <Renderer/VirtualTextureDamage.h>
#include <Renderer/VirtualTextureGpu.h>
#include <RendererShaders/RendererShaderTypes.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

#include "CapturedLogs.h"

// 볼륨에서 런타임 가상 텍스처를 만들고 바꾸는 규칙의 시험이다(Docs/Design/VirtualTexture 5.5절).
// 기록 장치로 돌고, 그리는 쪽은 받은 페이지를 적기만 한다.
using namespace rocks;
using namespace rocks::render;
using renderer_test::CapturedLogs;

namespace runtime_virtual_textures_tests_file {

constexpr RenderSceneId FirstScene{1, 1, 0};
constexpr RenderSceneId SecondScene{1, 1, 1};
constexpr RenderVirtualTextureId Texture{AssetId{Guid{0x5254, 1}}};
constexpr char CreateError[] =
    "Runtime virtual texture {Asset} could not be created ({Columns} x {Rows} tiles of {TileSize} "
    "texels): {Error}. It keeps {Locked} coarse pages in a pool of {Megabytes} MB. Materials that "
    "read it see no page";

TraceScopeName PaintName("RuntimeVirtualTexturesTests.Paint");

// 타일 4 × 4개이고 가장 거친 level은 한 타일이다. 1 MB 풀에는 타일 49개가 든다.
RenderVirtualTextureVolumeDesc VolumeDesc() noexcept {
    RenderVirtualTextureVolumeDesc desc;
    desc.texture = Texture;
    desc.values.content = VirtualTextureContent::BaseColor;
    desc.values.tileSize = VirtualTextureTileSize::Texels64;
    desc.values.tileCountLog2 = 2;
    desc.localToWorld.scale = Vec3d(1000.0, 1000.0, 500.0);
    desc.order = 1;
    return desc;
}

struct RecordingPainter final : public RuntimeVirtualTexturePainter {
    Result<void> Open(const SceneGpuFrame&, const RuntimeVirtualTextureShape&) noexcept override {
        return openError == ErrorCode::None ? Result<void>::Success()
                                            : Result<void>::Failure(openError);
    }

    bool Prepare(const RuntimeVirtualTextureSurface& surface,
                 const VirtualTexturePage&) noexcept override {
        lastAsked = surface.shape.localToWorld.translation;
        return ready;
    }

    Result<void> Paint(const RuntimeVirtualTextureSurface& surface,
                       const VirtualTextureProduceContext& context,
                       Span<const VirtualTexturePageTarget> pages) noexcept override {
        painted += pages.Size();
        lastSurface = surface;
        GraphPassAccesses accesses(context.graph);
        for (const GraphTexture& layer : context.layers) {
            accesses.Texture(layer, graphics::ResourceAccess::CopyDestination);
        }

        auto pass = context.graph.AddPass(PaintName, GraphPassKind::Copy, GraphPassFlags::None,
                                          accesses, [](GraphPassContext&) noexcept {});
        return pass ? Result<void>::Success() : Result<void>::Failure(pass.Error());
    }

    bool ready = true;
    ErrorCode openError = ErrorCode::None;
    usize painted = 0;
    Vec3d lastAsked;
    RuntimeVirtualTextureSurface lastSurface;
};

// 게임과 렌더러가 나눠 갖는 미리 부르기 하나다. 렌더러 몫은 bench에 넘긴다.
struct TestPreload {
    bool IsReady() const noexcept {
        return static_cast<bool>(state);
    }

    VirtualTexturePreloadState State() const noexcept {
        return state->State();
    }

    ErrorCode Error() const noexcept {
        return state->Error();
    }

    void Cancel() const noexcept {
        state->Cancel();
    }

    SharedPtr<VirtualTexturePreload> state;
};

// 볼륨 전체를 덮는 상자다.
Box<double> PreloadBox() noexcept {
    return Box<double>(Vec3d(0.0, 0.0, 0.0), Vec3d(1000.0, 1000.0, 500.0));
}

struct Bench {
    Bench() noexcept {
        graphs.device.MutableCaps().limits.textureSize2D = 16384;
        graphs.device.MutableCaps().limits.texelBufferElements = 1u << 27;
        settings.textures.poolSizeMegabytes = 1;
        opened = registered && shaders.ready && textures.Open(shaders.set).IsOk();
    }

    ~Bench() {
        textures.Release(graphs.device, retired);
    }

    static bool Register(shader::ShaderTypeRegistry& registry) noexcept {
        return registry.Register(EngineShaderTypes()) && registry.Register(RendererShaderTypes()) &&
               registry.RegisterVertexInputTypes(RendererVertexInputTypes()) && registry.Freeze();
    }

    static bool Apply(RenderVirtualTextureVolumeTable& table,
                      const SceneChangeList& changes) noexcept {
        if (!table.Reserve(changes)) {
            return false;
        }

        table.Apply(changes);
        table.Choose(true);
        return true;
    }

    static RenderVirtualTextureVolumeId VolumeId(uint32 index) noexcept {
        return RenderVirtualTextureVolumeId{SlotHandle{index, 1}};
    }

    bool Add(const RenderVirtualTextureVolumeDesc& desc, uint32 index = 0) noexcept {
        const RenderVirtualTextureVolumeAdd add{VolumeId(index), desc};
        SceneChangeList changes;
        changes.virtualTextureVolumeAdds = Span<const RenderVirtualTextureVolumeAdd>(&add, 1);
        return Apply(volumes, changes);
    }

    bool Change(const RenderVirtualTextureVolumeDesc& desc, uint32 index = 0) noexcept {
        const RenderVirtualTextureVolumeUpdate update{VolumeId(index), desc};
        SceneChangeList changes;
        changes.virtualTextureVolumeUpdates =
            Span<const RenderVirtualTextureVolumeUpdate>(&update, 1);
        return Apply(volumes, changes);
    }

    bool Remove(uint32 index = 0) noexcept {
        const RenderVirtualTextureVolumeId id = VolumeId(index);
        SceneChangeList changes;
        changes.virtualTextureVolumeRemoves = Span<const RenderVirtualTextureVolumeId>(&id, 1);
        return Apply(volumes, changes);
    }

    // 프레임 하나를 돈다. 그래프까지 성공했는지를 돌려준다.
    bool Frame() noexcept {
        RenderGraph graph(graphs.Next());
        const SceneGpuFrame frame{graphs.device, graphs.handles, graph,       cache,
                                  shaders.set,   retired,        graphs.frame};
        textures.SetSettings(settings.textures);
        textures.BeginFrame(frame);
        runtimeTextures.Update(frame, scene, volumes, settings, textures);
        textures.Update(scene, frame.number);
        const bool succeeded = textures.AddPasses(frame, scene).IsOk() && graph.Execute().IsOk();
        textures.Complete(succeeded);
        return succeeded;
    }

    bool Frames(uint32 count) noexcept {
        for (uint32 index = 0; index < count; ++index) {
            if (!Frame()) {
                return false;
            }
        }

        return true;
    }

    // 장면이 받은 것처럼 넘긴다. 실패하면 IsReady가 거짓이다.
    TestPreload Preload(const Box<double>& world, uint32 level,
                        RenderVirtualTextureId texture = Texture) noexcept {
        auto state = SharedPtr<VirtualTexturePreload>::TryMake(graphs.allocator);
        if (!state) {
            return {};
        }

        auto source =
            SharedPtr<VirtualTexturePreloadSource>::TryMake(graphs.allocator, state.Value());
        Array<VirtualTexturePreloadRequest> requests(graphs.allocator);
        if (!source || !requests.TryPushBack(VirtualTexturePreloadRequest{texture, world, level,
                                                                          Move(source.Value())})) {
            return {};
        }

        runtimeTextures.TakePreloads(scene, requests);
        return TestPreload{state.Value()};
    }

    VirtualTextureId Visible(RenderVirtualTextureId texture = Texture) const noexcept {
        return runtimeTextures.Visible(scene, texture);
    }

    VirtualTextureId Preparing(RenderVirtualTextureId texture = Texture) const noexcept {
        return runtimeTextures.Preparing(scene, texture);
    }

    testing::GraphBench graphs;
    shader::ShaderTypeRegistry registry{graphs.allocator};
    bool registered = Register(registry);
    testing::RegistryShaderSet shaders{graphs.allocator, graphs.device, registry};
    PipelineCache cache{graphs.allocator, graphs.device};
    Array<RenderHandle> retired{graphs.allocator};
    test::NFailAllocator memory{graphs.allocator};
    RuntimeVirtualTextureSettings settings;
    RenderVirtualTextureVolumeTable volumes{graphs.allocator};
    RecordingPainter painter;
    VirtualTextureGpu textures{memory};
    RuntimeVirtualTextures runtimeTextures{memory, painter};
    RenderSceneId scene = FirstScene;
    bool opened = false;
};

} // namespace runtime_virtual_textures_tests_file

using namespace runtime_virtual_textures_tests_file;

TEST(RuntimeVirtualTextures_MakesTheTextureOfAVolume) {
    Bench bench;
    REQUIRE(bench.opened && bench.Frame());
    CHECK(bench.Preparing().IsNull() && bench.Visible().IsNull());

    RenderVirtualTextureVolumeDesc desc = VolumeDesc();
    desc.localToWorld.translation = Vec3d(10.0, 20.0, 30.0);
    desc.localToWorld.scale.y = 500.0;
    REQUIRE(bench.Add(desc) && bench.Frame());
    const VirtualTextureId made = bench.Preparing();
    CHECK(!made.IsNull() && bench.Visible().IsNull());
    CHECK(bench.painter.painted == 1);
    CHECK(bench.painter.lastSurface.texture == Texture &&
          bench.painter.lastSurface.scene == FirstScene);
    CHECK(bench.painter.lastSurface.shape.localToWorld.translation == Vec3d(10.0, 20.0, 30.0));
    CHECK(bench.painter.lastSurface.shape.tiles == IntVec2(4, 2));
    CHECK(bench.painter.lastSurface.shape.maxLevel == 2);

    // 잠근 페이지가 그려진 다음 프레임부터 보인다.
    REQUIRE(bench.Frame());
    CHECK(bench.Visible() == made && bench.Preparing().IsNull());
    REQUIRE(bench.Frames(3));
    CHECK(bench.Visible() == made && bench.painter.painted == 1);
}

TEST(RuntimeVirtualTextures_KeepsTheOldTextureUntilTheNewOneIsReady) {
    Bench bench;
    REQUIRE(bench.opened && bench.Add(VolumeDesc()) && bench.Frames(2));
    const VirtualTextureId first = bench.Visible();
    REQUIRE(!first.IsNull());

    // 끄는 동안에는 프레임마다 바뀐다. 새것을 만들지 않는다.
    RenderVirtualTextureVolumeDesc desc = VolumeDesc();
    for (uint32 step = 1; step <= 4; ++step) {
        desc.localToWorld.translation.x = 10.0 * step;
        REQUIRE(bench.Change(desc) && bench.Frame());
        CHECK(bench.Visible() == first && bench.Preparing().IsNull());
    }

    // 멈춘 다음 프레임에 만든다. 그리지 못하는 동안에도 옛것이 보인다.
    bench.painter.ready = false;
    REQUIRE(bench.Frame());
    const VirtualTextureId second = bench.Preparing();
    CHECK(!second.IsNull() && bench.Visible() == first);
    uint32 visited = 0;
    bench.runtimeTextures.ForEach(FirstScene, Texture,
                                  [&](VirtualTextureId id, const RuntimeVirtualTextureSurface&) {
                                      CHECK(id == (visited == 0 ? first : second));
                                      ++visited;
                                  });
    CHECK(visited == 2);
    REQUIRE(bench.Frames(3));
    CHECK(bench.Visible() == first && bench.Preparing() == second);

    bench.painter.ready = true;
    REQUIRE(bench.Frames(2));
    CHECK(bench.Visible() == second && bench.Preparing().IsNull());
    CHECK(!bench.textures.System().Contains(first));
    CHECK(bench.painter.lastSurface.shape.localToWorld.translation.x == 40.0);
}

TEST(RuntimeVirtualTextures_ShowsAVolumeThatNeverStops) {
    Bench bench;
    CapturedLogs captured;
    LogInstallScope installed(captured.logs);
    RenderVirtualTextureVolumeDesc desc = VolumeDesc();
    REQUIRE(bench.opened && bench.Add(desc));
    // 첫 프레임부터 프레임마다 움직인다. 그리는 쪽이 늦어도 처음 만든 것을 버리지 않는다.
    bench.painter.ready = false;
    REQUIRE(bench.Frame());
    const VirtualTextureId first = bench.Preparing();
    REQUIRE(!first.IsNull());
    for (uint32 step = 1; step <= 8; ++step) {
        bench.painter.ready = step >= 3;
        desc.localToWorld.translation.x = 10.0 * step;
        REQUIRE(bench.Change(desc) && bench.Frame());
        CHECK(step < 4 ? bench.Preparing() == first && bench.Visible().IsNull()
                       : bench.Visible() == first && bench.Preparing().IsNull());
    }

    CHECK(captured.CountAll(LogLevel::Info) == 1);
    REQUIRE(bench.Frames(2));
    CHECK(!bench.Visible().IsNull() && bench.Visible() != first);
    CHECK(bench.painter.lastSurface.shape.localToWorld.translation.x == 80.0);
}

TEST(RuntimeVirtualTextures_DropsWhatItPreparedWhenTheVolumeChangesAgain) {
    Bench bench;
    REQUIRE(bench.opened && bench.Add(VolumeDesc()) && bench.Frames(2));
    const VirtualTextureId first = bench.Visible();
    bench.painter.ready = false;
    RenderVirtualTextureVolumeDesc desc = VolumeDesc();
    desc.values.tileCountLog2 = 3;
    REQUIRE(bench.Change(desc) && bench.Frames(2));
    const VirtualTextureId second = bench.Preparing();
    REQUIRE(!second.IsNull());

    // 다른 값이 오고 멈추면 버리고 새로 만든다.
    desc.values.tileCountLog2 = 1;
    REQUIRE(bench.Change(desc) && bench.Frame());
    CHECK(bench.Preparing() == second);
    REQUIRE(bench.Frame());
    const VirtualTextureId third = bench.Preparing();
    CHECK(!third.IsNull() && third != second && bench.Visible() == first);
    CHECK(!bench.textures.System().Contains(second));

    // 처음 값으로 돌아오면 있던 것을 그대로 쓴다.
    REQUIRE(bench.Change(VolumeDesc()) && bench.Frame());
    CHECK(bench.Preparing().IsNull() && bench.Visible() == first);
    CHECK(!bench.textures.System().Contains(third));
}

TEST(RuntimeVirtualTextures_KeepsTheTextureWhenThePictureIsTheSame) {
    Bench bench;
    REQUIRE(bench.opened && bench.Add(VolumeDesc()) && bench.Frames(2));
    const VirtualTextureId first = bench.Visible();
    RenderVirtualTextureVolumeDesc desc = VolumeDesc();
    desc.hidePrimitives = true;
    desc.scalabilityGroup = 1;
    REQUIRE(bench.Change(desc) && bench.Frames(3));
    CHECK(bench.Visible() == first && bench.Preparing().IsNull());

    // 이 그룹의 타일 수를 줄이면 새로 만든다.
    bench.settings.tileCountBias[1] = -1;
    REQUIRE(bench.Frames(3));
    CHECK(!bench.Visible().IsNull() && bench.Visible() != first);
    CHECK(bench.painter.lastSurface.shape.tiles == IntVec2(2, 2));
}

TEST(RuntimeVirtualTextures_RemovesTheOldTextureFirstWhenBothDoNotFit) {
    Bench bench;
    CapturedLogs captured;
    LogInstallScope installed(captured.logs);
    // 16페이지를 모두 잠근다. 타일 49개의 풀은 32개를 잠그지 못한다.
    RenderVirtualTextureVolumeDesc desc = VolumeDesc();
    desc.values.removeLowMips = 2;
    REQUIRE(bench.opened && bench.Add(desc) && bench.Frames(2));
    const VirtualTextureId first = bench.Visible();
    REQUIRE(!first.IsNull());
    desc.localToWorld.translation.x = 100.0;
    REQUIRE(bench.Change(desc) && bench.Frames(2));
    CHECK(bench.Visible().IsNull() && !bench.Preparing().IsNull());
    CHECK(!bench.textures.System().Contains(first));
    REQUIRE(bench.Frame());
    CHECK(!bench.Visible().IsNull());
    CHECK(captured.CountAll(LogLevel::Error) == 0);
}

TEST(RuntimeVirtualTextures_ReportsAFailureOnceAndTriesAgainWithMoreRoom) {
    Bench bench;
    CapturedLogs captured;
    LogInstallScope installed(captured.logs);
    REQUIRE(bench.opened && bench.Add(VolumeDesc()) && bench.Frames(2));
    REQUIRE(!bench.Visible().IsNull());
    // 64페이지를 잠글 자리가 없다. 옛것도 없앤다.
    RenderVirtualTextureVolumeDesc desc = VolumeDesc();
    desc.values.tileCountLog2 = 3;
    desc.values.removeLowMips = 3;
    REQUIRE(bench.Change(desc) && bench.Frames(5));
    CHECK(bench.Visible().IsNull() && bench.Preparing().IsNull());
    CHECK(captured.Count(LogLevel::Error, CreateError) == 1);
    // 자리만 옮기면 까닭이 같다.
    for (uint32 step = 1; step <= 4; ++step) {
        desc.localToWorld.translation.x = 10.0 * step;
        REQUIRE(bench.Change(desc) && bench.Frame());
    }

    // 다른 가상 텍스처가 없어져도 자리가 모자라면 조용하다.
    RenderVirtualTextureVolumeDesc other = VolumeDesc();
    other.texture = RenderVirtualTextureId{AssetId{Guid{0x5254, 2}}};
    REQUIRE(bench.Add(other, 1) && bench.Frames(2));
    CHECK(!bench.Visible(other.texture).IsNull());
    REQUIRE(bench.Remove(1) && bench.Frames(3));
    CHECK(bench.Visible().IsNull() && bench.Preparing().IsNull());
    CHECK(captured.CountAll(LogLevel::Error) == 1);

    bench.settings.textures.poolSizeMegabytes = 4;
    REQUIRE(bench.Frames(2));
    CHECK(!bench.Visible().IsNull());

    // 타일 수가 바뀐 실패는 다시 알린다.
    desc.values.tileCountLog2 = 5;
    desc.values.removeLowMips = 5;
    REQUIRE(bench.Change(desc) && bench.Frames(4));
    CHECK(bench.Visible().IsNull());
    CHECK(captured.Count(LogLevel::Error, CreateError) == 2);
}

// 그릴 수 없는 모양은 만들지 않는다. 그릴 수 있게 되면 만든다.
TEST(RuntimeVirtualTextures_WaitsForAPainterThatCannotOpen) {
    Bench bench;
    CapturedLogs captured;
    LogInstallScope installed(captured.logs);
    bench.painter.openError = ErrorCode::NotFound;
    REQUIRE(bench.opened && bench.Add(VolumeDesc()) && bench.Frames(3));
    CHECK(!bench.runtimeTextures.Exists(FirstScene, Texture));
    CHECK(captured.Count(LogLevel::Error, CreateError) == 1);
    CHECK(bench.painter.painted == 0 && bench.textures.PoolCount() == 0);

    bench.painter.openError = ErrorCode::None;
    REQUIRE(bench.Frame());
    CHECK(bench.runtimeTextures.Exists(FirstScene, Texture) && bench.Visible().IsNull());
    CHECK(!bench.runtimeTextures.Exists(SecondScene, Texture));
    REQUIRE(bench.Frame());
    CHECK(!bench.Visible().IsNull());

    // 모양이 바뀌었는데 그릴 수 없으면 옛것도 없앤다.
    bench.painter.openError = ErrorCode::NotFound;
    RenderVirtualTextureVolumeDesc desc = VolumeDesc();
    desc.values.compressTextures = !desc.values.compressTextures;
    REQUIRE(bench.Change(desc) && bench.Frames(2));
    CHECK(!bench.runtimeTextures.Exists(FirstScene, Texture));
    CHECK(captured.CountAll(LogLevel::Error) == 2);
}

// 이미 있는 것도 더는 채울 수 없으면 없앤다. 보이던 것이든 준비하던 것이든 같다. 다음 프레임에 될
// 수 있는 오류로는 없애지 않는다.
TEST(RuntimeVirtualTextures_DropsWhatCanNoLongerBeFilled) {
    Bench bench;
    REQUIRE((bench.opened && bench.Add(VolumeDesc()) && bench.Frames(2)));
    const VirtualTextureId first = bench.Visible();
    REQUIRE(!first.IsNull());
    for (const ErrorCode error : {ErrorCode::OutOfMemory, ErrorCode::NotReady}) {
        bench.painter.openError = error;
        REQUIRE(bench.Frame());
        CHECK(bench.Visible() == first);
    }

    bench.painter.openError = ErrorCode::NotFound;
    REQUIRE(bench.Frame());
    CHECK(!bench.runtimeTextures.Exists(FirstScene, Texture));
    CHECK(!bench.textures.System().Contains(first));

    bench.painter.openError = ErrorCode::None;
    bench.painter.ready = false;
    REQUIRE(bench.Frames(2));
    CHECK(bench.runtimeTextures.Exists(FirstScene, Texture) && bench.Visible().IsNull());
    bench.painter.openError = ErrorCode::NotFound;
    REQUIRE(bench.Frame());
    CHECK(!bench.runtimeTextures.Exists(FirstScene, Texture));
}

TEST(RuntimeVirtualTextures_RemovesWhatHasNoVolume) {
    Bench bench;
    REQUIRE(bench.opened && bench.Add(VolumeDesc()) && bench.Frames(2));
    const VirtualTextureId first = bench.Visible();
    bench.settings.enabled = false;
    REQUIRE(bench.Frame());
    CHECK(bench.Visible().IsNull() && !bench.textures.System().Contains(first));
    bench.settings.enabled = true;
    REQUIRE(bench.Frames(2));
    const VirtualTextureId second = bench.Visible();
    CHECK(!second.IsNull());

    REQUIRE(bench.Remove() && bench.Frame());
    CHECK(bench.Visible().IsNull() && !bench.textures.System().Contains(second));
}

TEST(RuntimeVirtualTextures_FollowsTheChosenVolume) {
    Bench bench;
    REQUIRE(bench.opened && bench.Add(VolumeDesc()) && bench.Frames(2));
    RenderVirtualTextureVolumeDesc other = VolumeDesc();
    other.localToWorld.translation.x = 500.0;
    other.order = 2;
    REQUIRE(bench.Add(other, 1) && bench.Frames(4));
    CHECK(!bench.Visible().IsNull());
    CHECK(bench.painter.lastSurface.shape.localToWorld.translation.x == 500.0);
    REQUIRE(bench.Remove(1) && bench.Frames(4));
    CHECK(!bench.Visible().IsNull());
    CHECK(bench.painter.lastSurface.shape.localToWorld.translation.x == 0.0);
}

// 세계 상자를 볼륨의 UV로 옮긴다. 볼륨 밖은 없고, 걸친 것은 자르고, 돌린 볼륨은 넉넉하게 덮는다.
TEST(RuntimeVirtualTextures_RegionOfAWorldBox) {
    Transform volume;
    volume.translation = Vec3d(1000.0, 2000.0, 0.0);
    volume.scale = Vec3d(1000.0, 500.0, 100.0);
    const auto region = RuntimeVirtualTextureRegion(
        volume, {Vec3d(1250.0, 2125.0, 10.0), Vec3d(1500.0, 2250.0, 20.0)});
    REQUIRE(region.HasValue());
    CHECK(math::Abs(region->min.x - 0.25f) < 1e-5f && math::Abs(region->min.y - 0.25f) < 1e-5f);
    CHECK(math::Abs(region->max.x - 0.5f) < 1e-5f && math::Abs(region->max.y - 0.5f) < 1e-5f);

    const auto clipped = RuntimeVirtualTextureRegion(
        volume, {Vec3d(0.0, 2250.0, -500.0), Vec3d(1100.0, 9000.0, 900.0)});
    REQUIRE(clipped.HasValue());
    CHECK(clipped->min.x == 0.0f && clipped->max.y == 1.0f);
    CHECK(math::Abs(clipped->max.x - 0.1f) < 1e-5f && math::Abs(clipped->min.y - 0.5f) < 1e-5f);

    const Box<double> outside[] = {{Vec3d(0.0, 2000.0, 0.0), Vec3d(999.0, 2500.0, 100.0)},
                                   {Vec3d(1000.0, 2501.0, 0.0), Vec3d(2000.0, 2600.0, 100.0)},
                                   {Vec3d(1000.0, 2000.0, 101.0), Vec3d(2000.0, 2500.0, 200.0)}};
    for (const Box<double>& box : outside) {
        CHECK(!RuntimeVirtualTextureRegion(volume, box).HasValue());
    }

    // 다시 그릴 범위는 자르지 않는다. 깊이가 겹치지 않는 것만 없다.
    const auto beside = RuntimeVirtualTextureDamageRegion(volume, outside[0]);
    REQUIRE(beside.HasValue());
    CHECK(math::Abs(beside->min.x + 1.0f) < 1e-5f && math::Abs(beside->max.x + 0.001f) < 1e-5f);
    CHECK(RuntimeVirtualTextureDamageRegion(volume, outside[1]).HasValue());
    CHECK(!RuntimeVirtualTextureDamageRegion(volume, outside[2]).HasValue());

    // Z로 90도 돌리면 세계 Y가 U, 세계 −X가 V다.
    volume.translation = Vec3d(0.0, 0.0, 0.0);
    volume.rotation = Quatd::FromUnitAxisAngle(Vec3d::Up(), math::HalfPi<double>);
    const auto turned =
        RuntimeVirtualTextureRegion(volume, {Vec3d(-250.0, 100.0, 0.0), Vec3d(-125.0, 200.0, 1.0)});
    REQUIRE(turned.HasValue());
    CHECK(math::Abs(turned->min.x - 0.1f) < 1e-5f && math::Abs(turned->max.x - 0.2f) < 1e-5f);
    CHECK(math::Abs(turned->min.y - 0.25f) < 1e-5f && math::Abs(turned->max.y - 0.5f) < 1e-5f);

    volume.scale.x = 0.0;
    const auto flat = RuntimeVirtualTextureRegion(volume, outside[0]);
    REQUIRE(flat.HasValue());
    CHECK(flat->min.x == 0.0f && flat->min.y == 0.0f && flat->max.x == 1.0f && flat->max.y == 1.0f);
}

// 바뀐 범위에 닿는 페이지만, 이 장면의 그 가상 텍스처에서만 다시 그린다.
TEST(RuntimeVirtualTextures_RedrawsWhatTheDamageTouches) {
    Bench bench;
    // 오래 보지 않은 타일은 다시 그리지 않고 버린다. 그 전에 모두 만들고 다시 그린다.
    bench.settings.textures.budget.pages = 32;
    REQUIRE(bench.opened && bench.Add(VolumeDesc()) && bench.Frames(3));
    const VirtualTextureId id = bench.Visible();
    REQUIRE(!id.IsNull());
    REQUIRE(bench.textures.Preload(id, VirtualTextureRegion{}, 0).IsOk());
    REQUIRE(bench.Frame());

    // level 0의 16장과 잠근 한 장이다. 두 번째 타일은 볼륨의 250–500 cm다.
    REQUIRE(bench.painter.painted == 17);
    const auto redrawn = [&bench](const VirtualTextureDamage& damage) noexcept {
        const usize before = bench.painter.painted;
        bench.runtimeTextures.Invalidate(bench.scene, damage, bench.textures, bench.graphs.frame);
        return bench.Frame() ? bench.painter.painted - before : ~usize{0};
    };
    VirtualTextureDamage damage(bench.graphs.allocator);
    CHECK(redrawn(damage) == 0);
    const Box<double> inside(Vec3d(300.0, 50.0, 0.0), Vec3d(310.0, 60.0, 10.0));
    damage.Add(Span<const RenderVirtualTextureId>(&Texture, 1), inside, false);
    CHECK(redrawn(damage) == 2);

    // 다른 가상 텍스처와 볼륨 밖의 것은 아무것도 다시 그리지 않는다.
    damage.Clear();
    const RenderVirtualTextureId other{AssetId{Guid{0x5254, 9}}};
    damage.Add(Span<const RenderVirtualTextureId>(&other, 1), inside, false);
    damage.Add(Span<const RenderVirtualTextureId>(&Texture, 1),
               Box<double>(Vec3d(0.0, 0.0, 600.0), Vec3d(1000.0, 1000.0, 700.0)), true);
    CHECK(redrawn(damage) == 0);
    bench.runtimeTextures.Invalidate(SecondScene, damage, bench.textures, bench.graphs.frame);
    CHECK(bench.Frame() && bench.painter.painted == 19);

    // 전체는 상자를 보지 않는다.
    damage.Clear();
    damage.AddAll(Texture, true);
    CHECK(redrawn(damage) == 17);
}

// 처음 것이 보이면 시작하고, 한 번씩 다 만들면 끝난다.
TEST(RuntimeVirtualTextures_PreloadsAWorldBox) {
    Bench bench;
    bench.settings.textures.budget.pages = 16;
    REQUIRE(bench.opened && bench.Add(VolumeDesc()));
    // 왼쪽 위 네 타일이다.
    TestPreload preload =
        bench.Preload(Box<double>(Vec3d(10.0, 10.0, 0.0), Vec3d(490.0, 490.0, 9.0)), 0);
    REQUIRE(preload.IsReady());
    REQUIRE(bench.Frame());
    CHECK(preload.State() == VirtualTexturePreloadState::Waiting);
    REQUIRE(bench.Frames(5));
    CHECK(preload.State() == VirtualTexturePreloadState::Done);
    CHECK(preload.Error() == ErrorCode::None);
    CHECK(bench.painter.painted == 5);

    // 볼륨 밖이면 바로 끝난다. 없는 level과 다른 가상 텍스처는 실패다.
    TestPreload outside =
        bench.Preload(Box<double>(Vec3d(0.0, 0.0, 600.0), Vec3d(9.0, 9.0, 700.0)), 0);
    TestPreload tooCoarse = bench.Preload(PreloadBox(), 9);
    TestPreload unknown =
        bench.Preload(PreloadBox(), 0, RenderVirtualTextureId{AssetId{Guid{0x5254, 9}}});
    REQUIRE(bench.Frame());
    CHECK(outside.State() == VirtualTexturePreloadState::Done);
    CHECK(tooCoarse.Error() == ErrorCode::InvalidArgument);
    CHECK(unknown.Error() == ErrorCode::NotFound);
    CHECK(bench.painter.painted == 5);
}

// 볼륨의 먼 쪽 끝에 닿기만 한 상자는 마지막 줄의 페이지를 만든다. 격자에 맞춘 스트리밍 셀이 그렇다.
TEST(RuntimeVirtualTextures_PreloadsABoxThatTouchesTheFarEdge) {
    Bench bench;
    REQUIRE(bench.opened && bench.Add(VolumeDesc()) && bench.Frames(3));
    const usize painted = bench.painter.painted;
    TestPreload side =
        bench.Preload(Box<double>(Vec3d(1000.0, 0.0, 0.0), Vec3d(2000.0, 1000.0, 500.0)), 0);
    REQUIRE(bench.Frames(4));
    CHECK(side.State() == VirtualTexturePreloadState::Done);
    CHECK(bench.painter.painted == painted + 4);
    TestPreload corner =
        bench.Preload(Box<double>(Vec3d(1000.0, 1000.0, 0.0), Vec3d(2000.0, 2000.0, 500.0)), 0);
    REQUIRE(bench.Frames(3));
    CHECK(corner.State() == VirtualTexturePreloadState::Done);
    CHECK(bench.painter.painted == painted + 4);
}

// 준비하던 것으로 바뀌면 새것에 다시 부른다. 옛것이 없어졌다고 끝난 것이 아니다.
TEST(RuntimeVirtualTextures_PreloadsAgainWhenTheTextureIsReplaced) {
    Bench bench;
    bench.settings.textures.budget.pages = 1;
    RenderVirtualTextureVolumeDesc desc = VolumeDesc();
    REQUIRE(bench.opened && bench.Add(desc) && bench.Frames(3));
    const VirtualTextureId first = bench.Visible();
    REQUIRE(!first.IsNull());
    TestPreload preload = bench.Preload(PreloadBox(), 0);
    desc.localToWorld.translation.x = 1.0;
    REQUIRE(bench.Change(desc));
    for (uint32 frame = 0; frame < 16 && bench.Visible() == first; ++frame) {
        CHECK(preload.State() == VirtualTexturePreloadState::Waiting);
        REQUIRE(bench.Frame());
    }

    REQUIRE(!bench.Visible().IsNull() && !(bench.Visible() == first));
    CHECK(preload.State() == VirtualTexturePreloadState::Waiting);
    for (uint32 frame = 0; frame < 40 && preload.State() == VirtualTexturePreloadState::Waiting;
         ++frame) {
        REQUIRE(bench.Frame());
    }

    CHECK(preload.State() == VirtualTexturePreloadState::Done);
}

// 끝나지 못할 것은 기다리지 않고 까닭을 알린다. 취소하면 더 만들지 않는다.
TEST(RuntimeVirtualTextures_PreloadsEndForEveryReason) {
    Bench bench;
    REQUIRE(bench.opened && bench.Add(VolumeDesc()));
    bench.painter.ready = false;
    TestPreload cancelled = bench.Preload(PreloadBox(), 0);
    TestPreload removed = bench.Preload(PreloadBox(), 0);
    REQUIRE(bench.Frames(2));
    CHECK(removed.State() == VirtualTexturePreloadState::Waiting);
    cancelled.Cancel();
    bench.painter.ready = true;
    REQUIRE(bench.Remove() && bench.Frame());
    CHECK(cancelled.State() == VirtualTexturePreloadState::Cancelled);
    CHECK(removed.State() == VirtualTexturePreloadState::Failed);
    CHECK(removed.Error() == ErrorCode::NotFound);

    REQUIRE(bench.Add(VolumeDesc(), 1) && bench.Frames(3));
    REQUIRE(!bench.Visible().IsNull());
    const usize painted = bench.painter.painted;
    TestPreload stopped = bench.Preload(PreloadBox(), 0);
    REQUIRE(bench.Frame());
    stopped.Cancel();
    REQUIRE(bench.Frames(4));
    // 시작한 프레임에 만든 것뿐이다.
    CHECK(bench.painter.painted <= painted + bench.settings.textures.budget.pages);

    TestPreload disabled = bench.Preload(PreloadBox(), 0);
    bench.settings.enabled = false;
    REQUIRE(bench.Frame());
    CHECK(disabled.Error() == ErrorCode::Unsupported);

    bench.settings.enabled = true;
    TestPreload scene = bench.Preload(PreloadBox(), 0);
    bench.runtimeTextures.RemoveScene(SecondScene);
    CHECK(scene.State() == VirtualTexturePreloadState::Waiting);
    bench.runtimeTextures.RemoveScene(FirstScene);
    CHECK(scene.Error() == ErrorCode::NotFound);
    TestPreload closed = bench.Preload(PreloadBox(), 0);
    bench.runtimeTextures.Clear();
    CHECK(closed.Error() == ErrorCode::NotFound);
}

// 가상 텍스처를 만들지 못하면 그 까닭으로 실패한다.
TEST(RuntimeVirtualTextures_PreloadsReportAFailedTexture) {
    Bench bench;
    CapturedLogs captured;
    LogInstallScope installed(captured.logs);
    RenderVirtualTextureVolumeDesc desc = VolumeDesc();
    // 64페이지를 모두 잠가야 한다. 타일 49개의 풀에 들지 않는다.
    desc.values.tileCountLog2 = 3;
    desc.values.removeLowMips = 3;
    REQUIRE(bench.opened && bench.Add(desc));
    TestPreload preload = bench.Preload(PreloadBox(), 0);
    REQUIRE(bench.Frame());
    CHECK(preload.State() == VirtualTexturePreloadState::Failed);
    CHECK(preload.Error() == ErrorCode::CapacityExceeded);
}

TEST(RuntimeVirtualTextures_ScenesDoNotShareTextures) {
    Bench bench;
    REQUIRE(bench.opened && bench.Add(VolumeDesc()) && bench.Frames(2));
    const VirtualTextureId first = bench.Visible();
    bench.scene = SecondScene;
    REQUIRE(bench.Frames(2));
    const VirtualTextureId second = bench.Visible();
    CHECK(!second.IsNull() && second != first);
    CHECK(bench.runtimeTextures.Visible(FirstScene, Texture) == first);

    bench.textures.RemoveScene(bench.graphs.device, SecondScene, bench.retired);
    bench.runtimeTextures.RemoveScene(SecondScene);
    CHECK(bench.Visible().IsNull());
    CHECK(bench.runtimeTextures.Visible(FirstScene, Texture) == first);
    REQUIRE(bench.Frames(2));
    CHECK(!bench.Visible().IsNull());
}

TEST(RuntimeVirtualTextures_RecoversFromEveryAllocationFailure) {
    for (uint64 failAt = 1; failAt < 200; ++failAt) {
        Bench bench;
        REQUIRE(bench.opened && bench.Add(VolumeDesc()));
        bench.memory.FailOnAttempt(failAt);
        (void)bench.Frame();
        (void)bench.Frame();
        const bool failed = bench.memory.Attempts() >= failAt;
        bench.memory.DisableFailure();
        REQUIRE(bench.Frames(4));
        CHECK(!bench.Visible().IsNull() && bench.Preparing().IsNull());
        if (!failed) {
            return;
        }
    }

    CHECK(false);
}
