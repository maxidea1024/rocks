#pragma once

#include "../../GraphView/Tests/GraphViewTestCommands.h"
#include "../../GraphView/Tests/GraphViewTestShaper.h"
#include "../Private/SoundGraphEditorRegistration.h"
#include "../Private/SoundGraphEditorWindow.h"
#include "SoundPreviewTestSupport.h"

#include <Base/Compiler.h>
#include <Core/Memory/SharedPtr.h>
#include <EditorBackend/AssetEditing/AssetEditing.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocuments.h>
#include <EditorBackend/GraphEditing/GraphCommands.h>
#include <EditorBackend/GraphEditing/GraphEditing.h>
#include <EditorFramework/Commands/EditorCommands.h>
#include <EditorFramework/Commands/GenericCommandIds.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <EditorFramework/Shell/AssetKindToken.h>
#include <EditorFramework/Shell/ShellAssetBrowsing.h>
#include <GraphView/GraphActionMenu.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphEditorCommandIds.h>
#include <Object/NativeClass.h>
#include <TestSupport/Test.h>
#include <UiCore/ManualClock.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Notifications/NotificationItem.h>
#include <UiFramework/Notifications/NotificationList.h>
#include <UiFramework/Text/TextLabel.h>

// SoundGraph 편집기 시험 장면이다(Docs/Design/AudioSystem 3.60a.4절): 미리듣기 장면에 셸 편집
// 기반(문서·그래프 세션·명령 셋·메뉴·알림 목록)과 편집기 등록을 더한다. 창은 셸 host 대신 시험이
// 공장으로 만들어 Application에 단다.
#if ROCKS_WITH_EDITOR_DATA

namespace rocks::sound_graph_editor_test {

using namespace rocks::editor_sound_test;

inline constexpr Vec2 EditorArea{1000, 600};

struct EditorScene {
    EditorScene(const char* projectTag, const char* engineTag) noexcept
        : preview(projectTag, engineTag), allocator(preview.sounds.env.allocator), sets(allocator),
          commands(allocator), menus(allocator), kinds(allocator, &preview.sounds.env.types),
          documents(allocator), edits(allocator, documents),
          editing(allocator, preview.sounds.Packages(), documents, editor::TransactionLimits{},
                  &preview.extensions.AssetPreSave()),
          graphs(allocator, editing, documents), graphCommands(graphs), browsing(allocator),
          app(allocator), registration(allocator) {
        ready = preview.ready && sets.ok && editing.Start() && graphs.Start() && StartCommands() &&
                StartUi();
        preview.extensions.AttachGraphEditing(&graphs);
    }

    ~EditorScene() noexcept {
        registration.Release();
        preview.extensions.AttachGraphEditing(nullptr);
        preview.notifications.Detach();
        details.Reset();
    }

    editor::SoundGraphEditorRegistration::Shell Shell() noexcept {
        return {.extensions = preview.extensions,
                .kinds = kinds,
                .commands = commands,
                .menus = menus,
                .notifications = preview.notifications,
                .player = preview.player};
    }

    // 편집기를 올리고 세부 패널 대역을 단다.
    bool Register() noexcept {
        if (!registration.Register(Shell(), {})) {
            return false;
        }

        auto token = preview.extensions.RegisterAssetDetails(
            {.make = editor::AssetDetailsFactory::CreateLambda(
                 [this](const editor::AssetDetailsArgs& args) noexcept {
                     return detailsFactory.IsBound() ? detailsFactory.Execute(args) : MakeDetails();
                 })});
        if (!token) {
            return false;
        }

        details = Move(token.Value());
        return true;
    }

    // id 에셋의 창 내용을 셸 host처럼 만든다. withGraphs가 거짓이면 그래프 편집 기반이 없다.
    Result<editor::AssetEditorContent> MakeContent(AssetId id, TypeId type,
                                                   bool withGraphs = true) noexcept {
        using Made = Result<editor::AssetEditorContent>;
        EditorPackageSet& packages = preview.sounds.Packages();
        if (packages.Find(id) == nullptr) {
            if (auto opened = packages.Open(id); !opened) {
                return Made::Failure(opened.Error());
            }
        }

        auto document = editing.OpenDocument(id);
        if (!document) {
            return Made::Failure(document.Error());
        }

        auto object =
            packages.Registry().FindChild(packages.Access(), packages.Find(id)->package, "");
        if (!object) {
            return Made::Failure(object.Error());
        }

        const editor::AssetEditorArgs args{.details = {.allocator = &allocator,
                                                       .document = document.Value(),
                                                       .commands = &edits,
                                                       .object = object.Value(),
                                                       .assets = &preview.sounds.scene.session,
                                                       .browsing = &browsing,
                                                       .shaper = SharedPtr<ui::TextShaper>(shaper)},
                                           .graphs = withGraphs ? &graphs : nullptr,
                                           .graphCommands = withGraphs ? &graphCommands : nullptr,
                                           .bindings = &commands.Bindings(),
                                           .window = hostWindow};
        return preview.extensions.MakeAssetEditor(type, args);
    }

    // 내용을 화면에 달고 그린다.
    bool Show(const editor::AssetEditorContent& content) noexcept {
        return content.element && root->TryAddSlot(content.element, 0) && Paint();
    }

    bool Paint() noexcept {
        return app.SynthesizePointerMoves().IsOk() &&
               app.UpdatePaintCache(ui::Geometry::Root(EditorArea, {}), 1).IsOk();
    }

    // element 아래의 첫 캔버스다.
    static editor::GraphCanvas* FindCanvas(ui::Element* element) noexcept {
        if (element == nullptr) {
            return nullptr;
        }

        if (auto* canvas = ui::ElementCast<editor::GraphCanvas>(element)) {
            return canvas;
        }

        for (usize at = 0; at < element->ChildCount(); ++at) {
            if (editor::GraphCanvas* canvas = FindCanvas(element->ChildAt(at))) {
                return canvas;
            }
        }

        return nullptr;
    }

    // at번째 알림의 두 줄이 이 글인지다.
    bool NoticeIs(usize at, StringView text, StringView subText) const noexcept {
        if (at >= list->Count()) {
            return false;
        }

        const ui::NotificationItem* item = list->Item(at);
        return item->TextElement()->GetText() == text && item->SubTextLabel() != nullptr &&
               item->SubTextLabel()->GetText() == subText;
    }

    // 저장 전 hook을 거치는 셸 저장이다.
    Result<void> SaveThroughHooks(uint64 id, AssetDiagnostic* failure = nullptr) noexcept {
        auto scope = preview.sounds.scene.session.BeginWrite();
        if (!scope) {
            return Result<void>::Failure(scope.Error());
        }

        return editing.Save(FixedId(id), scope.Value().Lock(), {}, nullptr, failure);
    }

    sound_preview_test::PreviewScene preview;
    Allocator& allocator;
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
    ui::Application app;
    SharedPtr<editor::test::GraphViewTestShaper> shaper;
    SharedPtr<ui::Overlay> root;
    SharedPtr<ui::NotificationList> list;
    editor::CommandSetToken genericToken;
    editor::CommandSetToken graphToken;
    editor::SoundGraphEditorRegistration registration;
    editor::ShellExtensionToken details;
    // 주면 대역 대신 이 세부 내용을 쓴다(Register 앞뒤 어느 때나).
    editor::AssetDetailsFactory detailsFactory;
    // 편집기가 알림을 띄울 창 서비스다.
    editor::AssetEditorWindow* hostWindow = nullptr;
    uint32 detailsMade = 0;
    uint32 detailsReleased = 0;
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
        app.SetClock(clock.Function());
        app.SetRoot(root);
        app.SetNotificationList(list);
        app.BeginFrame();
        preview.notifications.Attach(list, {});
        return Paint();
    }

    Result<editor::AssetDetailsContent> MakeDetails() noexcept {
        using Made = Result<editor::AssetDetailsContent>;
        auto element = SharedPtr<ui::Overlay>::TryMake(allocator, allocator);
        if (!element) {
            return Made::Failure(element.Error());
        }

        ++detailsMade;
        return Made::Success(
            {.element = SharedPtr<ui::Element>(element.Value()),
             .release = Delegate<void()>::CreateLambda([this]() noexcept { ++detailsReleased; })});
    }
};

// 창 하나를 연 장면이다. 끝나면 host처럼 내용을 놓는다.
struct WindowScene : EditorScene {
    using EditorScene::EditorScene;

    ~WindowScene() noexcept {
        CloseContent();
    }

    // 창 내용을 놓는다. 두 번째 호출은 무동작이다.
    void CloseContent() noexcept {
        if (content.release.IsBound()) {
            content.release.Execute();
        }

        content = {};
        window.Reset();
    }

    bool OpenWindow(AssetId id, TypeId type) noexcept {
        auto made = MakeContent(id, type);
        if (!made) {
            return false;
        }

        content = Move(made.Value());
        window = registration.WindowOf(*content.element);
        return window && window->Canvas() != nullptr && Show(content);
    }

    // 새 에셋을 만들어 연다.
    bool OpenNew(StringView path, TypeId type = ObjectTypeIdOf<SoundGraph>()) noexcept {
        auto made = registration.Create({.path = path, .type = type});
        if (!made) {
            return false;
        }

        asset = made.Value();
        return OpenWindow(asset, type);
    }

    editor::GraphCanvas& Canvas() noexcept {
        return *window->Canvas();
    }

    // 밀린 일이 없을 때까지 프레임을 돌린다.
    bool Settle() noexcept {
        for (uint32 frame = 0; frame < 16; ++frame) {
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

    usize NodeCount() noexcept {
        auto read = Canvas().Model()->Read();
        const nodegraph::Graph* graph =
            read ? read.Value().View().FindGraph(Canvas().Graph()) : nullptr;
        return graph != nullptr ? graph->nodes.Size() : 0;
    }

    usize EdgeCount() noexcept {
        auto read = Canvas().Model()->Read();
        const nodegraph::Graph* graph =
            read ? read.Value().View().FindGraph(Canvas().Graph()) : nullptr;
        return graph != nullptr ? graph->edges.Size() : 0;
    }

    // 노드 메뉴로 노드를 더한다.
    bool AddFromMenu(StringView displayName) noexcept {
        if (!Canvas().OpenActionMenu({400, 300}, {})) {
            return false;
        }

        editor::GraphActionMenu* menu = Canvas().OpenedActionMenu();
        for (usize at = 0; menu != nullptr && at < menu->EntryCount(); ++at) {
            if (menu->EntryAt(at).displayName == displayName) {
                return menu->ChooseEntry(at);
            }
        }

        return false;
    }

    editor::AssetEditorContent content;
    SharedPtr<editor::SoundGraphEditorWindow> window;
    AssetId asset{};
};

} // namespace rocks::sound_graph_editor_test

#endif // ROCKS_WITH_EDITOR_DATA
