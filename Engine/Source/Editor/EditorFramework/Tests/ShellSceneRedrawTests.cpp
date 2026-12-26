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

// 필요할 때만 그리는 viewport가 편집 표시(아이콘과 선)의 바뀜을 따라가는지 본다
// (Docs/Design/AudioSystem 3.63.13절).
using namespace rocks;
using namespace rocks::editor;

namespace shell_scene_redraw_tests_file {

namespace {

// 다시 그리라는 부름만 세는 공급자다.
class RedrawProvider final : public SceneViewProvider {
public:
    bool FillSceneView(render::ViewDesc&, render::ViewId) noexcept override {
        return false;
    }

    void OnSceneViewDrawn() noexcept override {
    }

    void OnSceneChanged() noexcept override {
        ++changed;
    }

    uint32 changed = 0;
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

} // namespace shell_scene_redraw_tests_file
