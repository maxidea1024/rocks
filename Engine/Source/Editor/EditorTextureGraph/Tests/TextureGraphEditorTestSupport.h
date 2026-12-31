#pragma once

#include "../../EditorBackend/Tests/EditorAssetSessionTestSupport.h"
#include "../../GraphView/Tests/GraphViewTestCommands.h"
#include "../../GraphView/Tests/GraphViewTestShaper.h"
#include "../Private/TextureGraphEditorRegistration.h"
#include "../Private/TextureGraphEditorWindow.h"
#include "../Private/TextureGraphPreviews.h"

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
#include <GraphView/GraphActionMenu.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphEditorCommandIds.h>
#include <GraphView/GraphSessionModel.h>
#include <Localization/TextContext.h>
#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphPinValue.h>
#include <NodeGraph/GraphReadView.h>
#include <NodeGraph/GraphSchema.h>
#include <Object/ModuleRegistration.h>
#include <Object/NativeClass.h>
#include <TestSupport/Test.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>
#include <TextureGraph/TextureGraph.generated.h>
#include <TextureGraph/TextureGraph.h>
#include <TextureGraph/TextureGraphModuleTypes.h>
#include <TextureGraphTools/TexturePinType.h>
#include <UiCore/ManualClock.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Notifications/NotificationItem.h>
#include <UiFramework/Notifications/NotificationList.h>
#include <UiFramework/Text/TextLabel.h>

// 텍스처 그래프 편집기 시험 장면이다(Docs/Design/TextureGraph.ko.md 9장): 디스크 임시 프로젝트의 셸
// 에셋 세션에 셸 편집 기반(문서·그래프 세션·명령 셋·메뉴·알림 목록)과 편집기 등록을 더한다. 창은 셸
// host 대신 시험이 공장으로 만들어 Application에 단다. renderer가 없어 그림은 계산만 한다.
#if ROCKS_WITH_EDITOR_DATA

namespace rocks::texture_graph_editor_test {

using namespace rocks::editor_session_test;

inline constexpr Vec2 TextureGraphEditorArea{1000, 600};
inline constexpr StringView TextureGraphPath = "/Game/Textures/TG_Test";

// 텍스처 에셋 타입 등록이다. 장면(세션)보다 먼저 만들어 나중에 부순다.
struct TextureGraphTypes {
    explicit TextureGraphTypes(AssetEnv& env) noexcept : modules(env.types, env.allocator) {
        ready = RegisterTextureTypes(modules).IsOk() && RegisterTextureGraphTypes(modules).IsOk();
    }

    ~TextureGraphTypes() noexcept {
        CHECK(modules.Unregister().IsOk());
    }

    ModuleRegistration modules;
    bool ready = false;
};

struct TextureGraphEditorScene {
    TextureGraphEditorScene(const char* projectTag, const char* engineTag) noexcept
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
        ready = sessionOpen && sets.ok && editing.Start() && graphs.Start() && StartCommands() &&
                StartUi();
        extensions.AttachGraphEditing(&graphs);
    }

    ~TextureGraphEditorScene() noexcept {
        CloseContent();
        registration.Release();
        extensions.AttachGraphEditing(nullptr);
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
    Result<editor::AssetEditorContent> MakeContent(AssetId id, bool withGraphs = true) noexcept {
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
                                           .bindings = &commands.Bindings()};
        return extensions.MakeAssetEditor(ObjectTypeIdOf<TextureGraph>(), args);
    }

    bool OpenWindow(AssetId id) noexcept {
        auto made = MakeContent(id);
        if (!made) {
            return false;
        }

        content = Move(made.Value());
        window = registration.WindowOf(*content.element);
        return window && window->Canvas() != nullptr && root->TryAddSlot(content.element, 0) &&
               Paint();
    }

    // 새 그래프를 만들어 연다.
    bool OpenNew() noexcept {
        auto made =
            registration.Create({.path = TextureGraphPath, .type = ObjectTypeIdOf<TextureGraph>()});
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
               app.UpdatePaintCache(ui::Geometry::Root(TextureGraphEditorArea, {}), 1).IsOk();
    }

    // 밀린 미리보기가 없을 때까지 프레임을 돌린다.
    bool Settle() noexcept {
        constexpr uint32 FrameLimit = 64;
        for (uint32 frame = 0; frame < FrameLimit; ++frame) {
            registration.Tick();
            if (!Paint()) {
                return false;
            }

            if (!registration.NeedsFrames()) {
                return true;
            }
        }

        return false;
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

    // Texture 노드의 에셋을 고른다. 편집기의 에셋 칸과 같은 길(schema의 EncodePinValue)이다.
    bool SetTexture(Guid node, AssetId texture) noexcept {
        const Guid graphId = window->Canvas()->Graph();
        nodegraph::GraphCommandList edit(allocator);
        {
            auto read = window->Canvas()->Model()->Read();
            if (!read) {
                return false;
            }

            const nodegraph::GraphReadView view = read.Value().View();
            const nodegraph::GraphSchema* schema =
                view.Registry().FindSchema(view.Document().domain);
            nodegraph::GraphPinValueQuery query;
            query.view = &view;
            query.graph = graphId;
            query.node = view.FindNode(*view.FindGraph(graphId), node);
            query.pin = Intern("Texture");
            query.type = static_cast<nodegraph::PinTypeId>(texturegraph::TexturePinType::Texture);
            query.allocator = &allocator;
            nodegraph::GraphPinValue value;
            value.kind = nodegraph::GraphPinValueKind::Asset;
            value.asset = texture.value;
            nodegraph::GraphPinValueReject reject;
            Array<uint8> bytes(allocator);
            if (schema == nullptr || !schema->EncodePinValue(query, value, bytes, reject) ||
                !edit.SetInputDefault(graphId, node, query.pin, bytes.View())) {
                return false;
            }
        }

        return window->Canvas()->Model()->Execute(edit, Text::FromValue("Set Texture")).IsSuccess();
    }

    // 열린 path 텍스처의 값이다. 없으면 null이다. 다음 편집 전까지만 쓴다.
    const Texture2D* FindTexture(StringView path) noexcept {
        const AssetIndexEntry* entry = scene.Entry(path);
        if (entry == nullptr ||
            (Packages().Find(entry->id) == nullptr && !Packages().Open(entry->id))) {
            return nullptr;
        }

        auto object = Packages().Registry().FindChild(Packages().Access(),
                                                      Packages().Find(entry->id)->package, "");
        if (!object) {
            return nullptr;
        }

        auto borrowed =
            Packages().Registry().Resolve<Texture2D>(Packages().Access(), object.Value());
        if (!borrowed) {
            return nullptr;
        }

        auto value = borrowed.Value().Get();
        return value ? value.Value() : nullptr;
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
    TextureGraphTypes types;
    SessionScene scene;
    // 편집 기반은 열린 세션의 편집 집합을 받는다. 그보다 먼저 연다.
    bool sessionOpen = false;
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
    editor::TextureGraphEditorRegistration registration;
    editor::EditDocument* opened = nullptr;
    editor::AssetEditorContent content;
    SharedPtr<editor::TextureGraphEditorWindow> window;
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

} // namespace rocks::texture_graph_editor_test

#endif // ROCKS_WITH_EDITOR_DATA
