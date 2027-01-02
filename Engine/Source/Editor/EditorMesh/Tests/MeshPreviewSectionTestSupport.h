#pragma once

#include "../../../Runtime/WorldIntegration/Tests/RenderSceneTestSupport.h"
#include "../Private/Preview/MeshPreview.h"
#include "../Private/Preview/MeshPreviewState.h"
#include "MeshPreviewTestSupport.h"

#include <EditorFramework/Commands/EditorCommands.h>
#include <EditorViewport/EditorPreviewAssets.h>
#include <EditorViewport/EditorPreviewScene.h>
#include <EditorViewport/EditorPreviewViewport.h>
#include <EditorViewport/EditorViewportCommands.h>

#include <Core/Memory/FrameArena.h>
#include <Core/Memory/UniquePtr.h>
#include <RenderBase/RenderLane.h>
#include <RenderData/EditorPicking.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Layout/Overlay.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>
#include <WorldIntegration/Components/StaticMeshLoadInfo.h>
#include <WorldIntegration/Rendering/RenderSceneConnection.h>

// 미리보기의 섹션을 클릭하는 시험들이 함께 쓰는 재료다: 렌더러 대역과, 창을 화면에 놓고 클릭의
// 답을 주는 시험대.
namespace mesh_preview_section_test {

using namespace mesh_preview_test;
using editor::MeshPreviewState;
using rocks::test::render_scene_test_support::FakeResources;

// 시험 창과 viewport 안의 누를 자리다(viewport는 왼쪽 0.8이고 툴바는 위에 있다).
inline constexpr Vec2 SectionWindow{1000.0f, 600.0f};
inline constexpr Vec2 SectionClickAt{300.0f, 300.0f};
// 답의 폭과 높이다. 누른 칸이 가운데다.
inline constexpr int32 AnswerSide = 3;
inline constexpr usize AnswerCenter = 4;

// 미리보기 World에 붙이는 렌더러 대역이다. 창보다 먼저 만들고, 창이 World를 놓은 뒤 부순다.
struct SectionRenderer {
    explicit SectionRenderer(PreviewWorlds& owner) noexcept : worlds(owner) {
        resources.sectionCount = 2;
        render::RenderLaneConfig config;
        config.mode = render::RenderLaneMode::Inline;
        config.hangTimeoutMs = 0;
        started = lane.Start(config).IsOk();
        auto made =
            UniquePtr<RenderSceneConnection>::TryMake(allocator, allocator, resources, lane);
        if (started && made && made.Value()->Start()) {
            connection = Move(made.Value());
        }
    }

    ~SectionRenderer() {
        connection.Reset();
        if (started) {
            CHECK(lane.Shutdown());
        }
    }

    bool Attach() noexcept {
        scene = worlds.last->GetSubsystem<RenderSceneSubsystem>();
        return connection && scene != nullptr && scene->AttachConnection(connection.Get()).IsOk();
    }

    // 바닥에 메시와 머티리얼을 준다. 다음 Frame이 그 인스턴스를 other에 적는다.
    bool GiveFloor(editor::EditorPreviewScene& preview) noexcept {
        resources.Ensure(editor::PreviewFloorMaterialId).state = MaterialRenderState::Ready;
        auto given = worlds.last->With<StaticMeshComponent>(
            preview.Floor(), [this](StaticMeshComponent& component) noexcept {
                StaticMeshLoadInfo info(allocator);
                info.materialSlotCount = 1;
                info.renderLodCount = 1;
                return info.renderSlotMaterials.TryPushBack(AssetId{}).IsOk() &&
                       component.ApplyLoadedMeshInfo(component.GetStaticMesh().asset, info).IsOk();
            });
        return given && given.Value();
    }

    // 미리보기를 갱신하고 packet 하나를 받아들인다. 스킨 메시를 새로 실었으면 그 인스턴스를 적는다.
    bool Frame() noexcept {
        (void)arena.Reset();
        worlds.Frame();
        connection->Update();
        RenderSceneFrame frame;
        if (!connection->BuildFrame(arena, nullptr, nullptr, frame)) {
            return false;
        }

        for (const auto& packet : frame.packets) {
            for (const render::RenderInstanceAdd& add : packet.changes.adds) {
                if (add.desc.kind == render::RenderInstanceKind::SkinnedMesh) {
                    body = add.id;
                    ++adds;
                } else {
                    other = add.id;
                }
            }

            for (const auto& update : packet.changes.meshUpdates) {
                swaps += update.id == body ? 1u : 0u;
            }
        }

        connection->Commit(true);
        return true;
    }

    SystemAllocator allocator;
    PreviewWorlds& worlds;
    render::testing::RecordingDevice device{allocator};
    render::RenderLane lane{allocator, device};
    FakeResources resources;
    FrameArena arena{allocator};
    UniquePtr<RenderSceneConnection> connection;
    RenderSceneSubsystem* scene = nullptr;
    render::RenderInstanceId body;
    // 바닥이다(GiveFloor).
    render::RenderInstanceId other;
    uint32 adds = 0;
    // body의 메시를 id를 둔 채 바꾼 횟수다.
    uint32 swaps = 0;
    bool started = false;
};

// 창 하나를 화면에 놓고 viewport를 누르는 시험대다.
struct SectionBench {
    // details를 주면 진짜 Inspector 세부가 있는 창이다. notices는 알림을 받을 창이다. menus를 주면
    // viewport에 툴바가 있다. meshExtensions는 스킨 메시 창에 붙일 확장이다.
    SectionBench(Scene& owner, MeshEditorKind kind, PreviewWorlds& worlds,
                 InspectorDetails* details = nullptr, editor::AssetEditorWindow* notices = nullptr,
                 editor::MenuRegistry* menus = nullptr,
                 const editor::MeshEditorExtensionRegistry* meshExtensions = nullptr) noexcept
        : scene(owner), commands(owner.allocator), set(owner.allocator), app(owner.allocator) {
        auto root = SharedPtr<ui::Overlay>::TryMake(scene.allocator, scene.allocator);
        if (!root || !editor::DefineEditorViewportCommands(set)) {
            return;
        }

        auto registered = commands.RegisterSet(editor::EditorViewportCommandSetName, set);
        if (!registered) {
            return;
        }

        token = Move(registered.Value());
        auto made =
            UniquePtr<PreviewWindow>::TryMake(scene.allocator, scene, kind, &worlds, &commands,
                                              details, notices, menus, meshExtensions);
        if (!made || !made.Value()->window) {
            return;
        }

        window = Move(made.Value());
        if (!root.Value()->TryAddChild(SharedPtr<ui::Element>(window->window->Docks()))) {
            return;
        }

        app.SetRoot(root.Value());
        for (uint32 frame = 0; frame < 3; ++frame) {
            if (!Frame()) {
                return;
            }
        }

        ready = window->window->Preview()->HasScene();
    }

    ~SectionBench() {
        if (window && window->window) {
            window->window->Release();
        }

        app.SetRoot({});
        app.Shutdown();
        window = nullptr;
        token.Reset();
    }

    bool Frame() noexcept {
        app.BeginFrame();
        return app.UpdatePaintCache(ui::Geometry::Root(SectionWindow, {}), 1).IsOk();
    }

    EditorPreviewViewport& Viewport() noexcept {
        return *window->Viewport();
    }

    MeshPreviewState& State() noexcept {
        return window->window->PreviewState();
    }

    void Click(input::MouseButton button = input::MouseButton::Left) noexcept {
        for (const ui::PointerEventType type :
             {ui::PointerEventType::Down, ui::PointerEventType::Up}) {
            ui::PointerEvent event{type, SectionClickAt};
            event.button = button;
            const Result<bool> routed = app.RoutePointer(event);
            CHECK(routed && routed.Value());
        }
    }

    // 클릭의 요청을 마지막 packet에 싣는다. 요청이 없으면 거짓이다.
    bool Send() noexcept {
        Array<render::EditorPickRequest> requests(scene.allocator);
        if (!Viewport().CollectEditorPicks(render::ViewDesc{}, requests) || requests.Size() != 1u) {
            return false;
        }

        Viewport().OnSceneViewDrawn();
        sent = requests[0];
        isSent = true;
        auto* rendering =
            window->window->Preview()->Scene()->GetWorld().GetSubsystem<RenderSceneSubsystem>();
        return rendering == nullptr || rendering->NoteEditorPickFrame(++sentFrame).IsOk();
    }

    // 클릭의 요청에 답한다: 칸 하나가 instance의 section이고 나머지는 비었다. 아직 싣지 않은
    // 요청은 먼저 싣는다. 요청이 없으면 거짓이다.
    bool Answer(render::RenderInstanceId instance, uint32 section,
                usize cell = AnswerCenter) noexcept {
        if (!isSent && !Send()) {
            return false;
        }

        isSent = false;
        render::EditorPickResult result(scene.allocator);
        result.request = sent.request;
        result.frame = sentFrame;
        result.origin = sent.point - IntVec2(AnswerSide / 2, AnswerSide / 2);
        result.size = IntVec2(AnswerSide, AnswerSide);
        for (usize index = 0; index < static_cast<usize>(AnswerSide * AnswerSide); ++index) {
            const bool hit = index == cell;
            if (!result.instances.TryPushBack(hit ? instance : render::RenderInstanceId{}) ||
                !result.sections.TryPushBack(hit ? section : render::EditorPickNoSection)) {
                return false;
            }
        }

        Viewport().OnEditorPickResult(result);
        return true;
    }

    Scene& scene;
    editor::EditorCommands commands;
    ui::CommandSet set;
    editor::CommandSetToken token;
    ui::Application app;
    UniquePtr<PreviewWindow> window;
    // 마지막으로 실은 요청과 그 프레임이다.
    render::EditorPickRequest sent;
    uint64 sentFrame = 0;
    bool isSent = false;
    bool ready = false;
};

} // namespace mesh_preview_section_test
