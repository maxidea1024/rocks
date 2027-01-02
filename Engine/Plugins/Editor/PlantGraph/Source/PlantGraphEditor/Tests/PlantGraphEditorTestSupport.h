#pragma once

#include "../../../../../../Source/Editor/EditorViewport/Tests/PreviewTestHost.h"

#include <EditorBackend/Tests/EditorAssetSessionTestSupport.h>
#include <GraphView/Tests/GraphViewTestCommands.h>
#include <GraphView/Tests/GraphViewTestShaper.h>
#include "../Private/Window/PlantGraphRegistration.h"
#include "../Private/Window/PlantGraphWindow.h"

#include <Base/Compiler.h>
#include <Core/Memory/SharedPtr.h>
#include <EditorBackend/AssetEditing/AssetEditing.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/Documents/EditDocuments.h>
#include <EditorBackend/GraphEditing/GraphCommands.h>
#include <EditorBackend/GraphEditing/GraphEditing.h>
#include <EditorFramework/Commands/EditorCommands.h>
#include <EditorFramework/Commands/GenericCommandIds.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <EditorFramework/Shell/ShellAssetBrowsing.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EditorFramework/Shell/AssetDetailsExtension.h>
#include <GraphView/GraphActionMenu.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphEditorCommandIds.h>
#include <GraphView/GraphSessionModel.h>
#include <Localization/TextContext.h>
#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphReadView.h>
#include <Object/ModuleRegistration.h>
#include <Object/NativeClass.h>
#include <TestSupport/Test.h>
#include <PlantGraph/PlantGraph.generated.h>
#include <PlantGraph/PlantGraph.h>
#include <PlantGraph/PlantGraphModule.h>
#include <ProceduralMesh/ProceduralMeshModule.h>
#include <Platform/Thread.h>
#include <UiCore/ManualClock.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Notifications/NotificationItem.h>
#include <UiFramework/Notifications/NotificationList.h>
#include <UiFramework/Text/TextLabel.h>

// 식물 그래프 편집기 시험 장면이다(Docs/Design/Foliage 21.12절): 디스크 임시 프로젝트의 셸
// 에셋 세션에 셸 편집 기반(문서·그래프 세션·명령 셋·메뉴·알림 목록)과 편집기 등록을 더한다. 창은 셸
// host 대신 시험이 공장으로 만들어 Application에 단다. 미리보기 World는 있으나 그리지는
// 않는다.
#if ROCKS_WITH_EDITOR_DATA

namespace rocks::plant_graph_editor_test {

using namespace rocks::editor_session_test;

inline constexpr Vec2 PlantGraphEditorArea{1000, 600};
inline constexpr StringView PlantGraphPath = "/Game/Plants/PG_Test";

// 세부 정보가 노드의 값을 담는 대리 객체의 타입을 등록한다. 생성 헤더가 EditorBackend의 것이라 따로
// 컴파일한다.
Result<void> RegisterEditorBackendTypes(ModuleRegistration& modules) noexcept;

// 식물 그래프 타입 등록이다. 장면(세션)보다 먼저 만들어 나중에 부순다.
struct PlantGraphTypes {
    explicit PlantGraphTypes(AssetEnv& env) noexcept : modules(env.types, env.allocator) {
        ready =
            RegisterPlantGraphTypes(modules).IsOk() && RegisterEditorBackendTypes(modules).IsOk();
    }

    ~PlantGraphTypes() noexcept {
        CHECK(modules.Unregister().IsOk());
    }

    ModuleRegistration modules;
    bool ready = false;
};

// 줄기의 컴포넌트까지 아는 미리보기 World를 만든다.
struct PlantPreviewWorlds {
    PlantPreviewWorlds() noexcept : modules(host.types, host.allocator) {
        isReady = host.registered && RegisterProceduralMeshTypes(modules).IsOk();
    }

    ~PlantPreviewWorlds() {
        CHECK(modules.Unregister().IsOk());
    }

    editor_viewport_test::PreviewHost host;
    ModuleRegistration modules;
    bool isReady = false;
};

struct PlantGraphEditorScene {
    PlantGraphEditorScene(const char* projectTag, const char* engineTag) noexcept
        : types(env), scene(env, projectTag, engineTag),
          sessionOpen(env.Ready() && types.ready && scene.Prepare(env, nullptr) && scene.Open(env)),
          allocator(env.allocator), extensions(allocator), sets(allocator), commands(allocator),
          menus(allocator), kinds(allocator, &env.types), documents(allocator),
          edits(allocator, documents),
          editing(allocator, scene.session.Packages(), documents, editor::TransactionLimits{},
                  &extensions.AssetPreSave()),
          graphs(allocator, editing, documents), graphCommands(graphs), browsing(allocator),
          app(allocator), registration(allocator) {
        extensions.AttachAssetSession(&scene.session);
        scene.session.SetReimportEditing(&editing);
        ready = sessionOpen && worlds.isReady && sets.ok && editing.Start() && graphs.Start() &&
                StartCommands() && StartUi() && StartDetails();
        extensions.AttachGraphEditing(&graphs);
    }

    ~PlantGraphEditorScene() noexcept {
        CloseContent();
        registration.Release();
        extensions.AttachGraphEditing(nullptr);
        scene.session.SetReimportEditing(nullptr);
        notifications.Detach();
    }

    EditorPackageSet& Packages() noexcept {
        return scene.session.Packages();
    }

    bool Register() noexcept {
        return registration
            .Register({.extensions = extensions,
                       .kinds = kinds,
                       .commands = commands,
                       .menus = menus,
                       .notifications = notifications},
                      {})
            .IsOk();
    }

    // id 에셋의 창 내용을 셸 host처럼 만든다. withGraphs가 거짓이면 그래프 편집 기반이 없다.
    Result<editor::AssetEditorContent>
    MakeContent(AssetId id, bool withGraphs = true,
                TypeId type = ObjectTypeIdOf<PlantGraph>()) noexcept {
        using Made = Result<editor::AssetEditorContent>;
        if (Packages().Find(id) == nullptr) {
            if (auto opened = Packages().Open(id); !opened) {
                return Made::Failure(opened.Error());
            }
        }

        auto document = editing.OpenDocument(id);
        if (!document) {
            return Made::Failure(document.Error());
        }

        auto object =
            Packages().Registry().FindChild(Packages().Access(), Packages().Find(id)->package, "");
        if (!object) {
            return Made::Failure(object.Error());
        }

        opened = document.Value();
        const editor::AssetEditorArgs args{.details = {.allocator = &allocator,
                                                       .document = document.Value(),
                                                       .commands = &edits,
                                                       .object = object.Value(),
                                                       .assets = &scene.session,
                                                       .browsing = &browsing,
                                                       .shaper = SharedPtr<ui::TextShaper>(shaper)},
                                           .graphs = withGraphs ? &graphs : nullptr,
                                           .graphCommands = withGraphs ? &graphCommands : nullptr,
                                           .bindings = &commands.Bindings(),
                                           .preview = {.worlds = &worlds.host}};
        return extensions.MakeAssetEditor(type, args);
    }

    bool OpenWindow(AssetId id) noexcept {
        auto made = MakeContent(id);
        if (!made) {
            return false;
        }

        content = Move(made.Value());
        window = registration.GraphWindowOf(*content.element);
        return window && window->Canvas() != nullptr && root->TryAddSlot(content.element, 0) &&
               Paint();
    }

    // 새 그래프를 만들어 연다.
    bool OpenNew() noexcept {
        auto made =
            registration.Create({.path = PlantGraphPath, .type = ObjectTypeIdOf<PlantGraph>()});
        if (!made) {
            return false;
        }

        asset = made.Value();
        return OpenWindow(asset);
    }

    // 창 내용을 놓는다. 두 번째 호출은 할 일이 없다.
    void CloseContent() noexcept {
        if (content.release.IsBound()) {
            content.release.Execute();
        }

        content = {};
        window.Reset();
    }

    bool Paint() noexcept {
        return app.SynthesizePointerMoves().IsOk() &&
               app.UpdatePaintCache(ui::Geometry::Root(PlantGraphEditorArea, {}), 1).IsOk();
    }

    // 시계를 한 프레임 보내 예약한 일을 하고 창을 갱신한다.
    void Step() noexcept {
        clock.Advance(1.0 / 60.0);
        app.BeginFrame();
        registration.Tick();
    }

    // 밀린 계산이 없을 때까지 프레임을 돌린다.
    bool Settle() noexcept {
        constexpr uint32 FrameLimit = 60000;
        for (uint32 frame = 0; frame < FrameLimit; ++frame) {
            Step();
            if (!Paint()) {
                return false;
            }

            if (!registration.NeedsFrames()) {
                // Details 탭은 대상을 다음 프레임에 바꾼다.
                Step();
                return Paint();
            }

            platform::SleepFor(1);
        }

        return false;
    }

    // 노드를 고른 뒤 계산이 끝날 때까지 기다린다.
    bool Select(Guid node) noexcept {
        const Guid nodes[] = {node};
        window->Canvas()->SetSelection(nodes);
        return Settle();
    }

    bool IsCurrent() const noexcept {
        return window->Session()->State() == plant::PlantSessionState::Current;
    }

    Name Intern(StringView text) noexcept {
        auto name = Packages().Registry().Names()->TryIntern(text);
        return name ? name.Value() : Name();
    }

    // 보이는 그래프에서 type인 첫 노드다.
    Guid FindNode(StringView type) noexcept {
        auto read = window->Canvas()->Model()->Read();
        const nodegraph::Graph* graph =
            read ? read.Value().View().FindGraph(window->Canvas()->Graph()) : nullptr;
        for (usize at = 0; graph != nullptr && at < graph->nodes.Size(); ++at) {
            if (graph->nodes[at].type == Intern(type)) {
                return graph->nodes[at].id;
            }
        }

        return {};
    }

    // 노드 메뉴로 노드를 더한다.
    bool AddFromMenu(StringView displayName) noexcept {
        editor::GraphCanvas& canvas = *window->Canvas();
        if (!canvas.OpenActionMenu({400, 300}, {})) {
            return false;
        }

        editor::GraphActionMenu* menu = canvas.OpenedActionMenu();
        for (usize at = 0; menu != nullptr && at < menu->EntryCount(); ++at) {
            if (menu->EntryAt(at).displayName == displayName) {
                return menu->ChooseEntry(at);
            }
        }

        return false;
    }

    // from의 출력 핀을 to의 입력 핀에 잇는다.
    bool Connect(Guid from, StringView fromPin, Guid to, StringView toPin) noexcept {
        nodegraph::GraphEdge edge;
        edge.fromNode = from;
        edge.fromPin = Intern(fromPin);
        edge.toNode = to;
        edge.toPin = Intern(toPin);
        nodegraph::GraphCommandList edit(allocator);
        return edit.Connect(window->Canvas()->Graph(), edge) &&
               window->Canvas()->Model()->Execute(edit, Text::FromValue("Connect")).IsSuccess();
    }

    bool NoticeIs(usize at, StringView text, StringView subText) const noexcept {
        if (at >= list->Count()) {
            return false;
        }

        const ui::NotificationItem* item = list->Item(at);
        return item->TextElement()->GetText() == text && item->SubTextLabel() != nullptr &&
               item->SubTextLabel()->GetText() == subText;
    }

    AssetEnv env;
    PlantGraphTypes types;
    SessionScene scene;
    // 편집 기반은 열린 세션의 편집 집합을 받는다. 그보다 먼저 연다.
    bool sessionOpen = false;
    PlantPreviewWorlds worlds;
    Allocator& allocator;
    editor::ShellExtensions extensions;
    editor::EditorNotifications notifications;
    editor::test::GraphViewTestCommands sets;
    editor::EditorCommands commands;
    editor::MenuRegistry menus;
    editor::AssetKindRegistry kinds;
    editor::EditDocuments documents;
    editor::EditCommands edits;
    editor::AssetEditing editing;
    editor::GraphEditing graphs;
    editor::GraphCommands graphCommands;
    editor::ShellAssetBrowsing browsing;
    ui::ManualClock clock;
    SourceTextContextProvider source;
    ui::Application app;
    SharedPtr<editor::test::GraphViewTestShaper> shaper;
    SharedPtr<ui::Overlay> root;
    SharedPtr<ui::NotificationList> list;
    editor::CommandSetToken genericToken;
    editor::CommandSetToken graphToken;
    editor::ShellExtensionToken details;
    uint32 detailsReleased = 0;
    plant::PlantGraphRegistration registration;
    editor::EditDocument* opened = nullptr;
    editor::AssetEditorContent content;
    SharedPtr<plant::PlantGraphWindow> window;
    AssetId asset{};
    bool ready = false;

private:
    bool StartCommands() noexcept {
        auto generic = commands.RegisterSet(editor::GenericCommandSetName, sets.generic);
        auto graph = commands.RegisterSet(editor::GraphEditorCommandSetName, sets.graphEditor);
        if (!generic || !graph) {
            return false;
        }

        genericToken = Move(generic.Value());
        graphToken = Move(graph.Value());
        return true;
    }

    bool StartDetails() noexcept {
        auto made = extensions.RegisterAssetDetails(
            {.make = editor::AssetDetailsFactory::CreateLambda(
                 [this](const editor::AssetDetailsArgs&) noexcept { return MakeDetails(); }),
             .lease = {}});
        if (!made) {
            return false;
        }

        details = Move(made.Value());
        return true;
    }

    Result<editor::AssetDetailsContent> MakeDetails() noexcept {
        using Made = Result<editor::AssetDetailsContent>;
        auto frame = SharedPtr<ui::Frame>::TryMake(allocator, allocator);
        if (!frame) {
            return Made::Failure(frame.Error());
        }

        return Made::Success(
            {.element = SharedPtr<ui::Element>(frame.Value()),
             .release = Delegate<void()>::CreateLambda([this]() noexcept { ++detailsReleased; }),
             .retarget = Delegate<Result<void>(const editor::AssetDetailsTargets&)>::CreateLambda(
                 [](const editor::AssetDetailsTargets&) noexcept {
                     return Result<void>::Success();
                 })});
    }

    bool StartUi() noexcept {
        auto madeShaper =
            SharedPtr<editor::test::GraphViewTestShaper>::TryMake(allocator, allocator);
        auto overlay = SharedPtr<ui::Overlay>::TryMake(allocator, allocator);
        if (!madeShaper || !overlay) {
            return false;
        }

        shaper = madeShaper.Value();
        root = overlay.Value();
        auto made = SharedPtr<ui::NotificationList>::TryMake(
            allocator, allocator, SharedPtr<ui::TextShaper>(shaper), ui::Platform{});
        if (!made || !root->TryAddSlot(made.Value(), 1)) {
            return false;
        }

        list = made.Value();
        app.SetTextContextProvider(&source);
        app.SetClock(clock.Function());
        app.SetRoot(root);
        app.SetNotificationList(list);
        app.BeginFrame();
        notifications.Attach(list, {});
        return Paint();
    }
};

} // namespace rocks::plant_graph_editor_test

#endif // ROCKS_WITH_EDITOR_DATA
