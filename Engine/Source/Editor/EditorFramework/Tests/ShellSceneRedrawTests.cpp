#include "../../../Runtime/WorldIntegration/Tests/RenderSceneTestSupport.h"
#include "TexturePreviewTestBench.h"

#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <EditorFramework/Rendering/SceneViewProvider.h>
#include <EditorFramework/Rendering/SceneViewRegistry.h>
#include <Object/ModuleRegistration.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>
#include <World/World.h>
#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>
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

} // namespace

TEST(EditorFramework_ShellSceneRedrawsWhenVisualizersChange) {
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
