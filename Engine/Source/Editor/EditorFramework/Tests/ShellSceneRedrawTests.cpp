#include "../../../Runtime/WorldIntegration/Tests/RenderSceneTestSupport.h"
#include "TexturePreviewTestBench.h"

#include <Config/ConfigContext.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <EditorFramework/Rendering/SceneViewProvider.h>
#include <EditorFramework/Rendering/SceneViewRegistry.h>
#include <Object/ModuleRegistration.h>
#include <Object/TypeRegistry.h>
#include <RenderData/TextureStreamingSettings.h>
#include <Renderer/RendererSettings.h>
#include <TestSupport/Test.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>
#include <World/Actor.generated.h>
#include <World/Camera/NearClipPlane.h>
#include <World/World.h>
#include <WorldIntegration/Components/BillboardComponent.generated.h>
#include <WorldIntegration/Components/BillboardComponent.h>
#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>
#include <WorldIntegration/WorldIntegrationSettings.h>
#include <WorldIntegration/WorldIntegrationTypes.h>

// 필요할 때만 그리는 viewport가 편집 표시(아이콘과 선)의 바뀜(Docs/Design/AudioSystem 3.63.13절)과
// 텍스처 기다림의 끝(Docs/Design/TextureStreaming 5.7.7절)을 따라가는지 본다.
using namespace rocks;
using namespace rocks::editor;

namespace shell_scene_redraw_tests_file {

namespace {

// 다시 그리라는 부름을 세는 공급자다. draws가 참일 때만 view를 채운다.
class RedrawProvider final : public SceneViewProvider {
public:
    bool FillSceneView(render::ViewDesc& view, render::ViewId id) noexcept override {
        view.id = id;
        view.cameraLocation = location;
        view.renderSize = IntVec2(64, 64);
        return draws;
    }

    void OnSceneViewDrawn() noexcept override {
    }

    void OnSceneChanged() noexcept override {
        ++changed;
    }

    uint32 changed = 0;
    bool draws = false;
    Vec3d location;
};

// 셸 프레임과 렌더 장면이 읽는 설정이다(제품에서는 셸 스레드에 늘 묶여 있다). 장면보다 먼저 만든다.
struct FrameSettings {
    bool Start(StringView name = {}, StringView value = {}) noexcept {
        config::ConfigContext& context = config.Context();
        return render::RegisterRendererSettings(context).IsOk() &&
               RegisterWorldIntegrationSettings(context).IsOk() &&
               RegisterCameraSettings(context).IsOk() &&
               (name.IsEmpty() ||
                context.AddAssignment(config::ConfigLayer::Session, "test", name, value).IsOk()) &&
               context.Sync().IsOk() && context.CompleteStartup().IsOk();
    }

    test::config::ConfigFixture config{test::config::DevelopmentRules()};
};

// 렌더 장면을 가진 편집 World 하나다.
struct SceneWorld {
    explicit SceneWorld(uint64 context) noexcept : types(allocator), modules(types, allocator) {
        if (!RegisterWorldIntegrationTypes(modules)) {
            return;
        }

        const WorldSubsystemType subsystem = RenderSceneSubsystem::Type();
        WorldDesc desc;
        desc.name = "ShellSceneRedraw";
        desc.context = {context, 1};
        desc.kind = WorldKind::Editor;
        desc.subsystems = Span<const WorldSubsystemType>(&subsystem, 1);
        auto made = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (made && made.Value()->Initialize()) {
            world = Move(made.Value());
            scene = world->GetSubsystem<RenderSceneSubsystem>();
        }
    }

    ~SceneWorld() noexcept {
        world.Reset();
        CHECK(modules.Unregister().IsOk());
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    UniquePtr<World> world;
    RenderSceneSubsystem* scene = nullptr;
};

constexpr uint64 StreamedAsset = 31;
// 한 변이 16이면 mip이 다섯이고, 작은 둘이 상주 꼬리다. 나머지는 스트리머가 올린다.
constexpr uint32 StreamedMips = 5;

// 큰 mip이 따로 있는 텍스처 하나를 자리를 모르는 사용자가 쓰게 한다(화면과 상관없이 모든 mip을
// 요구한다).
bool StartStreaming(texture_preview_test::TexturePreviewTestBench& bench) noexcept {
    texture_cache_test::TextureNode node{StreamedAsset};
    node.side = 1u << (StreamedMips - 1);
    node.sidecar = true;
    if (!bench.assets.AddTexture(node) || !bench.Start()) {
        return false;
    }

    TextureRenderCache& cache = *bench.assets.cache;
    const AssetId asset = asset_test::FixedId(StreamedAsset);
    return cache.Acquire(asset, TextureUserKind::Streamed).IsOk() &&
           cache.Streamer().AddUnmeasuredUser(asset).IsOk();
}

// 셸의 프레임 하나다. 그 앞에 에셋 읽기를 끝낸다.
void RunShellFrame(texture_preview_test::TexturePreviewTestBench& bench) noexcept {
    CHECK(bench.assets.Settle());
    bench.scenes->Frame();
}

// 큰 mip까지 다 올라오기를 기다린다. 캐시가 텍스처를 쓸 수 있다고 하기 전에는 스트리머가 아직 그
// 텍스처를 모르므로, 장치에 작은 mip이 있어도 다 끝났다는 답을 믿지 않는다.
bool SettleTextures(texture_preview_test::TexturePreviewTestBench& bench) noexcept {
    constexpr uint32 MaxFrames = 400;
    for (uint32 frame = 0; frame < MaxFrames; ++frame) {
        RunShellFrame(bench);
        const TextureRenderInfo info =
            bench.assets.InfoOf(StreamedAsset, TextureUserKind::Streamed);
        if (info.state == TextureRenderState::Ready && bench.scenes->AreTexturesSettled()) {
            return true;
        }
    }

    return false;
}

} // namespace

TEST(EditorFramework_ShellSceneRedrawsWhenVisualizersChange) {
    FrameSettings settings;
    REQUIRE(settings.Start());
    texture_preview_test::TexturePreviewTestBench bench;
    REQUIRE(bench.Start());
    SceneWorld first(0x53535231ull);
    SceneWorld second(0x53535232ull);
    REQUIRE(first.scene != nullptr && second.scene != nullptr);
    REQUIRE(first.scene->AttachConnection(bench.connection.Get()) &&
            second.scene->AttachConnection(bench.connection.Get()));
    SceneViewRegistry& views = bench.scenes->Views();
    RedrawProvider drawsFirst;
    RedrawProvider drawsSecond;
    auto one = views.Add(*first.world, drawsFirst);
    auto two = views.Add(*second.world, drawsSecond);
    REQUIRE(one && two);
    views.NoteScene(*first.world, first.scene->SceneId());
    views.NoteScene(*second.world, second.scene->SceneId());
    bench.scenes->Frame();
    CHECK(drawsFirst.changed == 0 && drawsSecond.changed == 0);

    // 그 World의 화면만 한 번 다시 그린다.
    first.scene->NotifyVisualizersChanged();
    bench.scenes->Frame();
    CHECK(drawsFirst.changed == 1 && drawsSecond.changed == 0);
    bench.scenes->Frame();
    CHECK(drawsFirst.changed == 1 && drawsSecond.changed == 0);

    // 항목이 들고 나도 다시 그린다.
    auto added = second.scene->AddVisualizer(ObjectHandle{}, RenderVisualizerKind::Arrow);
    REQUIRE(added);
    bench.scenes->Frame();
    CHECK(drawsFirst.changed == 1 && drawsSecond.changed == 1);
    second.scene->RemoveVisualizer(added.Value());
    bench.scenes->Frame();
    CHECK(drawsFirst.changed == 1 && drawsSecond.changed == 2);
}

// 텍스처의 큰 mip이 다 올라오면 그 장면을 한 번 다시 그린다. 렌더러가 그때까지 첫 캡처를 미루기
// 때문이다. 그 프레임에는 보낼 바뀜이 없어서 packet만 보아서는 알 수 없다.
TEST(EditorFramework_ShellSceneRedrawsWhenTextureWaitEnds) {
    FrameSettings settings;
    REQUIRE(settings.Start());
    test::render_scene_test_support::SceneRig rig;
    REQUIRE((rig.Begin() && rig.AttachSecondWorld()));
    REQUIRE(test::render_scene_test_support::Prime(rig));
    REQUIRE(rig.Settle());
    texture_preview_test::TexturePreviewTestBench bench;
    REQUIRE(bench.Start());
    bench.scenes->AttachConnection(nullptr, nullptr, nullptr);
    bench.scenes->AttachConnection(rig.connection.Get(), bench.caches.Get(),
                                   bench.assets.cache.Get());
    SceneViewRegistry& views = bench.scenes->Views();
    RedrawProvider first;
    RedrawProvider second;
    auto one = views.Add(*rig.world, first);
    auto two = views.Add(*rig.secondWorld, second);
    REQUIRE((one && two));
    views.NoteScene(*rig.world, rig.scene->SceneId());
    views.NoteScene(*rig.secondWorld, rig.secondScene->SceneId());
    bench.scenes->Frame();
    CHECK((first.changed == 0 && second.changed == 0));

    // 올라오는 동안에는 다시 그리지 않는다.
    rig.resources.settlingTextures = 1;
    rig.resources.settlingWorld = rig.scene->TextureWorld();
    bench.scenes->Frame();
    bench.scenes->Frame();
    CHECK((first.changed == 0 && second.changed == 0));

    // 다 올라온 프레임에 그 World의 화면만 한 번 다시 그린다.
    rig.resources.settlingTextures = 0;
    bench.scenes->Frame();
    CHECK((first.changed == 1 && second.changed == 0));
    bench.scenes->Frame();
    CHECK((first.changed == 1 && second.changed == 0));
    CHECK(bench.scenes->FramesSubmitted() == 0);
    bench.scenes->AttachConnection(nullptr, nullptr, nullptr);
}

// 아이콘의 텍스처가 다 올라오면 그 장면을 한 번 다시 그린다. 그때까지 셸은 프레임을 이어서 돌린다.
TEST(EditorFramework_ShellSceneRedrawsWhenIconsArrive) {
    FrameSettings settings;
    REQUIRE(settings.Start());
    test::render_scene_test_support::SceneRig rig;
    REQUIRE(rig.Begin());
    REQUIRE(test::render_scene_test_support::Prime(rig));
    REQUIRE(rig.Settle());
    texture_preview_test::TexturePreviewTestBench bench;
    REQUIRE(bench.Start());
    bench.scenes->AttachConnection(nullptr, nullptr, nullptr);
    bench.scenes->AttachConnection(rig.connection.Get(), bench.caches.Get(),
                                   bench.assets.cache.Get());
    SceneViewRegistry& views = bench.scenes->Views();
    RedrawProvider view;
    auto added = views.Add(*rig.world, view);
    REQUIRE(added);
    views.NoteScene(*rig.world, rig.scene->SceneId());

    const AssetId sprite = asset_test::FixedId(StreamedAsset);
    auto& icon = rig.resources.Ensure(sprite);
    icon.textureState = TextureRenderState::Loading;
    icon.dimension = graphics::TextureDimension::Texture2D;
    icon.textureWidth = 1;
    icon.textureHeight = 1;
    auto actor = rig.world->SpawnActor<Actor>();
    REQUIRE(actor);
    auto billboard = rig.world->AddComponent<BillboardComponent>(actor.Value());
    REQUIRE(billboard);
    REQUIRE(rig.world->With<BillboardComponent>(
        billboard.Value(), [&](BillboardComponent& value) noexcept {
            SoftObjectRef<Texture> picture(rig.allocator);
            value.SetHiddenInGame(false);
            return picture.TryAssign(sprite, {}) ? value.SetSprite(picture)
                                                 : Result<void>::Failure(ErrorCode::OutOfMemory);
        }));
    REQUIRE(rig.world->Tick(1.0 / 60.0));
    bench.scenes->Frame();
    bench.scenes->Frame();
    const uint32 placed = view.changed;
    CHECK(!bench.scenes->AreTexturesSettled());
    bench.scenes->Frame();
    CHECK(view.changed == placed);

    icon.textureState = TextureRenderState::Ready;
    bench.scenes->Frame();
    CHECK((view.changed == placed + 1 && bench.scenes->AreTexturesSettled()));
    bench.scenes->Frame();
    CHECK(view.changed == placed + 1);
    bench.scenes->AttachConnection(nullptr, nullptr, nullptr);
}

// 큰 mip이 올라온 프레임에 모든 화면을 한 번 다시 그린다. 텍스처 handle이 그대로라 packet에는 바뀐
// 것이 없다. 아직 읽는 동안에는 그리지 않지만, 셸이 프레임을 계속 돌리도록 덜 끝났다고 답한다.
TEST(EditorFramework_ShellSceneRedrawsWhenMipsArrive) {
    FrameSettings settings;
    REQUIRE(settings.Start());
    texture_preview_test::TexturePreviewTestBench bench;
    bench.assets.streamed.hold = true;
    REQUIRE(StartStreaming(bench));
    SceneWorld world(0x53535234ull);
    REQUIRE(world.scene != nullptr);
    RedrawProvider view;
    auto added = bench.scenes->Views().Add(*world.world, view);
    REQUIRE(added);
    for (uint32 frame = 0; frame < 8; ++frame) {
        RunShellFrame(bench);
    }

    const uint32 tail = bench.assets.DeviceMips(StreamedAsset);
    CHECK((tail != 0 && tail < StreamedMips && !bench.assets.streamed.held.IsEmpty()));
    CHECK((view.changed == 0 && !bench.scenes->AreTexturesSettled()));

    bench.assets.streamed.hold = false;
    bench.assets.streamed.Complete();
    REQUIRE(SettleTextures(bench));
    CHECK(bench.assets.DeviceMips(StreamedAsset) == StreamedMips);
    CHECK(view.changed == 1);
    RunShellFrame(bench);
    CHECK((view.changed == 1 && bench.scenes->AreTexturesSettled()));
}

// 편집하는 텍스처가 저절로 흐려지면 안 되므로 `mip_bias`는 에디터 화면에 듣지 않는다.
TEST(EditorFramework_ShellSceneIgnoresTheTextureMipBias) {
    FrameSettings settings;
    REQUIRE(settings.Start("render.texture_streaming.mip_bias", "3"));
    REQUIRE(render::TextureStreamingSettingsFromCVars().mipBias == 3);
    texture_preview_test::TexturePreviewTestBench bench;
    REQUIRE(StartStreaming(bench));
    REQUIRE(SettleTextures(bench));
    CHECK(bench.assets.cache->Streamer().IsEnabled());
    CHECK(bench.assets.DeviceMips(StreamedAsset) == StreamedMips);
}

// 다시 그리지 않은 view도 메시 LOD를 고르는 데 남는다. 그린 적이 없거나 등록을 푼 view는 없다.
TEST(EditorFramework_UndrawnViewsStayInLodSelection) {
    SceneWorld bench(0x53535233ull);
    REQUIRE(bench.scene != nullptr);
    SceneViewRegistry views(bench.allocator);
    RedrawProvider realtime;
    RedrawProvider onDemand;
    RedrawProvider hidden;
    realtime.draws = true;
    realtime.location = Vec3d(1.0, 0.0, 0.0);
    onDemand.draws = true;
    onDemand.location = Vec3d(2.0, 0.0, 0.0);
    auto one = views.Add(*bench.world, realtime);
    auto two = views.Add(*bench.world, onDemand);
    auto three = views.Add(*bench.world, hidden);
    REQUIRE(one && two && three);
    // 연결의 BuildFrame처럼 채운 view를 장면에 준다.
    const auto frame = [&]() noexcept {
        render::ViewDesc filled[3];
        const uint32 count =
            SceneViewRegistry::ViewSource(&views, *bench.world, Span<render::ViewDesc>(filled, 3));
        CHECK(bench.scene->SetStreamingViews(Span<const render::ViewDesc>(filled, count)));
        views.NotifyDrawn();
        return bench.scene->LodViews();
    };
    CHECK(frame().Size() == 2);
    onDemand.draws = false;
    for (int32 round = 0; round < 3; ++round) {
        realtime.location.x += 10.0;
        const Span<const MeshLodView> kept = frame();
        REQUIRE(kept.Size() == 2);
        CHECK(kept[0].origin == onDemand.location && kept[1].origin == realtime.location);
    }

    // 다시 그리면 새 자리다.
    onDemand.draws = true;
    onDemand.location = Vec3d(3.0, 0.0, 0.0);
    const Span<const MeshLodView> redrawn = frame();
    REQUIRE(redrawn.Size() == 2);
    CHECK(redrawn[1].origin == onDemand.location);
    onDemand.draws = false;
    two.Value().Reset();
    CHECK(frame().Size() == 1);
    realtime.draws = false;
    CHECK(frame().Size() == 1);
}

} // namespace shell_scene_redraw_tests_file
