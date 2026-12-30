#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Collision/CollisionWorker.h"
#include "../Private/Collision/ConvexDecompositionPanel.h"
#include "../Private/Collision/ConvexDecompositionTab.h"
#include "../Private/Collision/MeshCollisionCommands.h"
#include "../Private/Collision/MeshCollisionTools.h"
#include "../Private/MeshEditorCommands.h"
#include "../Private/MeshEditorWindow.h"
#include "MeshCollisionTestSupport.h"
#include "MeshEditorWindowTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Optional.h>
#include <EditorFramework/Shell/AssetBrowsingProvider.h>
#include <EditorFramework/Shell/AssetEditorExtension.h>
#include <EditorFramework/Shell/AssetWindowReimport.h>
#include <EditorFramework/Shell/ShellAssetBrowsing.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EditorMesh/MeshEditorIds.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Menus/MenuRow.h>
#include <UiFramework/Text/PlainLabel.h>

// 충돌 명령과 메뉴 시험이다(Docs/Design/MeshEditor 16.4절 3–5·7·9–12): 창의 명령 목록이 충돌 도구를
// 부르고, 조건마다 켜짐이 맞고, 메뉴는 연 때의 클립보드·고름·소스 파일로 켜진다.
namespace mesh_collision_commands_tests_file {

using namespace rocks;
using namespace mesh_collision_test;
using editor::CollisionWorker;
using editor::MeshCollisionTools;
using editor::MeshEditorKind;
using editor::MeshEditorWindow;
using mesh_editor_window_test::EmptyDetails;

namespace {

constexpr uint64 CrateId = 7321;
constexpr StringView SourcePath = "C:/Art/Box.fbx";

// 고른 에셋을 시험이 정하는 브라우저다.
class PickedAssets final : public editor::AssetBrowsingProvider {
public:
    explicit PickedAssets(Allocator& allocator) noexcept : picked(allocator) {
    }

    Result<void> SelectedAssets(Array<AssetId>& out) noexcept override {
        ++reads;
        return out.TryAppend(picked.View());
    }

    Result<void> ShowAssets(Span<const AssetId>) noexcept override {
        return Result<void>::Success();
    }

    Result<void> ImportInto(StringView) noexcept override {
        return Result<void>::Success();
    }

    Result<void> BeginCreate(editor::AssetInlineCreateArgs&&) noexcept override {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    Array<AssetId> picked;
    uint32 reads = 0;
};

// 소스 파일 하나를 기록한 재임포트다.
class RecordedSource final : public editor::AssetWindowReimport {
public:
    bool CanReimport() const noexcept override {
        return false;
    }

    bool IsBusy() const noexcept override {
        return false;
    }

    Result<void> Request(editor::AssetReimportMode, DoneCallback&&) noexcept override {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    Result<void> SourceFile(String& out, bool& found) const noexcept override {
        found = exists;
        return out.TryAssign(SourcePath);
    }

    bool exists = true;
};

// 정적 메시 창 하나와 그 명령 목록이다.
struct CommandBench {
    CommandBench() noexcept
        : host(scene.allocator, ""), browsing(scene.allocator), picked(scene.allocator),
          worker(scene.allocator), extensions(scene.allocator), bindings(scene.allocator),
          question(scene.allocator), revealed(scene.allocator) {
        (void)TestClipboard().TryAssign("");
        auto details = extensions.RegisterAssetDetails(EmptyDetails(scene.allocator));
        auto madeSet = SharedPtr<ui::CommandSet>::TryMake(scene.allocator, scene.allocator);
        auto madeWindow = SharedPtr<MeshEditorWindow>::TryMake(scene.allocator, scene.allocator);
        if (!scene.ready || !details || !madeSet || !madeWindow || !PutBoxes(scene, true) ||
            !browsing.AddProvider(picked, nullptr, {}) ||
            !editor::DefineMeshEditorCommands(MeshEditorKind::Static, *madeSet.Value())) {
            return;
        }

        token = Move(details.Value());
        editor::AssetEditorArgs args;
        args.details.allocator = &scene.allocator;
        args.details.document = scene.boxDoc;
        args.details.commands = &scene.commands;
        args.details.object = scene.box;
        args.details.shaper = scene.shaper;
        args.details.assets = &scene.assets.session;
        args.details.browsing = &browsing;
        args.bindings = &bindings;
        args.reimport = &reimport;
        args.window = &host;
        if (!madeWindow.Value()->Build({.kind = MeshEditorKind::Static,
                                        .editor = &args,
                                        .extensions = &extensions,
                                        .collisionWorker = &worker}) ||
            madeWindow.Value()->Collision() == nullptr) {
            return;
        }

        window = Move(madeWindow.Value());
        auto made = editor::MakeMeshEditorCommandList(scene.allocator, MeshEditorKind::Static,
                                                      madeSet.Value(), bindings, window);
        if (!made) {
            return;
        }

        list = Move(made.Value());
        MeshCollisionTools& tools = *window->Collision();
        tools.SetPlatform(ui::Platform{.readClipboardText = &ReadTestClipboard,
                                       .writeClipboardText = &WriteTestClipboard});
        tools.SetConfirmHook(
            Delegate<void(const Text&, MeshCollisionTools::ConfirmReply&&)>::CreateRaw(
                this, &CommandBench::Ask));
        tools.SetRevealHook(Delegate<void(StringView)>::CreateLambda(
            [this](StringView path) noexcept { CHECK(revealed.TryAssign(path)); }));
        ready = true;
    }

    ~CommandBench() noexcept {
        if (window) {
            window->Release();
        }

        browsing.RemoveProvider(picked);
    }

    void Ask(const Text& message, MeshCollisionTools::ConfirmReply&& reply) noexcept {
        ++asks;
        RecordingWindow::Keep(message, question);
        pending = Move(reply);
    }

    bool Run(Guid command) noexcept {
        return list->Execute(command);
    }

    usize Shapes() noexcept {
        usize count = 0;
        CHECK(scene.ReadBox([&count](const StaticMesh& mesh) noexcept {
            count = mesh.simpleCollision.ElementCount();
            return true;
        }));
        return count;
    }

    usize Boxes() noexcept {
        usize count = 0;
        CHECK(scene.ReadBox([&count](const StaticMesh& mesh) noexcept {
            count = mesh.simpleCollision.boxes.Size();
            return true;
        }));
        return count;
    }

    Scene scene;
    RecordingWindow host;
    editor::ShellAssetBrowsing browsing;
    PickedAssets picked;
    RecordedSource reimport;
    CollisionWorker worker;
    editor::ShellExtensions extensions;
    ui::BindingManager bindings;
    editor::ShellExtensionToken token;
    SharedPtr<MeshEditorWindow> window;
    SharedPtr<ui::CommandList> list;
    String question;
    String revealed;
    MeshCollisionTools::ConfirmReply pending;
    uint32 asks = 0;
    bool ready = false;
};

// 연 메뉴 하나다. 두 묶음을 차례로 채운다.
struct OpenMenu {
    explicit OpenMenu(CommandBench& bench) noexcept
        : allocator(bench.scene.allocator), app(allocator) {
        auto overlay = SharedPtr<ui::Overlay>::TryMake(allocator, allocator);
        if (!overlay) {
            return;
        }

        app.SetRoot(overlay.Value());
        Allocator* labels = &allocator;
        auto context = SharedPtr<ui::MenuContext>::TryMake(
            allocator, allocator, app,
            ui::MenuLabelFactory::CreateLambda(
                [labels, shaper = bench.scene.shaper](const Text& text,
                                                      const ui::FontStyle& style) noexcept {
                    return ui::MakeStyledLabel(*labels, shaper, text, style);
                }));
        if (!context) {
            return;
        }

        ui::MenuBuilder builder(context.Value(), nullptr);
        for (const bool tools : {false, true}) {
            editor::FillMeshCollisionMenu(builder, *bench.list, tools);
        }

        auto made = builder.MakePanel();
        if (made && overlay.Value()->TryAddSlot(made.Value(), 0)) {
            panel = made.Value();
        }
    }

    ~OpenMenu() noexcept {
        app.SetRoot({});
        app.Shutdown();
    }

    ui::MenuRow* Row(usize index) const noexcept {
        for (usize at = 0; panel && at < panel->ChildCount(); ++at) {
            auto* row = ui::ElementCast<ui::MenuRow>(panel->ChildAt(at));
            if (row != nullptr && index-- == 0) {
                return row;
            }
        }

        return nullptr;
    }

    ui::MenuRow* Find(StringView label) const noexcept {
        for (usize index = 0; ui::MenuRow* row = Row(index); ++index) {
            if (row->LabelText() == label) {
                return row;
            }
        }

        return nullptr;
    }

    bool IsEnabled(StringView label) const noexcept {
        const ui::MenuRow* row = Find(label);
        CHECK(row != nullptr);
        return row != nullptr && row->IsEnabled();
    }

    Allocator& allocator;
    ui::Application app;
    SharedPtr<ui::MenuPanel> panel;
};

} // namespace

// 명령은 창의 충돌 도구를 부르고, 형상과 고름에 따라 켜진다.
TEST(MeshCollisionCommands_Editing) {
    CommandBench bench;
    REQUIRE(bench.ready);
    const Guid needsShapes[] = {
        editor::StaticMeshConvertBoxesCommand, editor::StaticMeshRemoveCollisionCommand,
        editor::StaticMeshDeleteCollisionCommand, editor::StaticMeshDuplicateCollisionCommand,
        editor::StaticMeshCopyCollisionCommand};
    for (const Guid& command : needsShapes) {
        CHECK(bench.list->IsMapped(command) && !bench.list->IsEnabled(command) &&
              !bench.Run(command));
    }

    const Guid adds[] = {
        editor::StaticMeshAddBoxCollisionCommand,     editor::StaticMeshAddSphereCollisionCommand,
        editor::StaticMeshAddCapsuleCollisionCommand, editor::StaticMeshAdd10DopXCollisionCommand,
        editor::StaticMeshAdd10DopYCollisionCommand,  editor::StaticMeshAdd10DopZCollisionCommand,
        editor::StaticMeshAdd18DopCollisionCommand,   editor::StaticMeshAdd26DopCollisionCommand};
    usize count = 0;
    for (const Guid& command : adds) {
        CHECK(bench.list->IsEnabled(command) && bench.Run(command));
        ++count;
        CHECK(bench.Shapes() == count);
    }

    // 마지막에 더한 형상이 골라져 있다.
    for (const Guid& command : needsShapes) {
        CHECK(bench.list->IsEnabled(command));
    }

    CHECK(bench.Run(editor::StaticMeshDuplicateCollisionCommand) && bench.Shapes() == count + 1);
    CHECK(bench.Run(editor::StaticMeshDeleteCollisionCommand) && bench.Shapes() == count);
    CHECK(!bench.list->IsEnabled(editor::StaticMeshDeleteCollisionCommand) &&
          bench.list->IsEnabled(editor::StaticMeshRemoveCollisionCommand));
    CHECK(bench.Run(editor::StaticMeshRemoveCollisionCommand) && bench.Shapes() == 0u);

    // 내용을 놓으면 모두 꺼지고, 창이 사라져도 목록은 꺼진 채 남는다.
    bench.window->Release();
    CHECK(bench.window->Collision() == nullptr);
    CHECK(!bench.list->IsEnabled(editor::StaticMeshAddBoxCollisionCommand) &&
          !bench.list->IsEnabled(editor::StaticMeshAutoConvexCommand));
    bench.window.Reset();
    CHECK(!bench.Run(editor::StaticMeshAddBoxCollisionCommand));
}

// 메뉴의 항목 차례와 연 때의 켜짐이다. 클립보드는 여는 동안 한 번만 본다.
TEST(MeshCollisionCommands_Menu) {
    CommandBench bench;
    REQUIRE(bench.ready);
    bench.reimport.exists = false;
    const StringView rows[] = {"Add Sphere Simplified Collision",
                               "Add Capsule Simplified Collision",
                               "Add Box Simplified Collision",
                               "Add 10DOP-X Simplified Collision",
                               "Add 10DOP-Y Simplified Collision",
                               "Add 10DOP-Z Simplified Collision",
                               "Add 18DOP Simplified Collision",
                               "Add 26DOP Simplified Collision",
                               "Convert Boxes to Convex",
                               "Remove Collision",
                               "Delete Selected Collision",
                               "Duplicate Selected Collision",
                               "Copy Selected Collision",
                               "Paste Copied Collision",
                               "Auto Convex Collision",
                               "Copy Collision from Selected Static Mesh",
                               "Find Source"};
    {
        const OpenMenu menu(bench);
        for (usize index = 0; index < sizeof(rows) / sizeof(rows[0]); ++index) {
            const ui::MenuRow* row = menu.Row(index);
            REQUIRE(row != nullptr);
            CHECK(row->LabelText() == rows[index]);
        }

        CHECK(menu.Row(sizeof(rows) / sizeof(rows[0])) == nullptr);
        CHECK(menu.IsEnabled("Add Box Simplified Collision") &&
              menu.IsEnabled("Auto Convex Collision"));
        CHECK(!menu.IsEnabled("Convert Boxes to Convex") && !menu.IsEnabled("Remove Collision") &&
              !menu.IsEnabled("Copy Selected Collision") &&
              !menu.IsEnabled("Paste Copied Collision") &&
              !menu.IsEnabled("Copy Collision from Selected Static Mesh") &&
              !menu.IsEnabled("Find Source"));
        // 연 뒤에 바뀐 클립보드는 다음에 열 때 본다.
        REQUIRE(bench.Run(editor::StaticMeshAddBoxCollisionCommand));
        REQUIRE(bench.Run(editor::StaticMeshCopyCollisionCommand));
        CHECK(!menu.IsEnabled("Paste Copied Collision"));
    }

    bench.reimport.exists = true;
    const OpenMenu again(bench);
    CHECK(again.IsEnabled("Paste Copied Collision") && again.IsEnabled("Find Source") &&
          again.IsEnabled("Copy Selected Collision"));
    again.Find("Paste Copied Collision")->Invoke();
    CHECK(bench.Boxes() == 2u);
    again.Find("Find Source")->Invoke();
    CHECK(bench.revealed.View() == SourcePath);

    // 읽기 전용 문서에서는 Copy·Auto Convex·Find Source만 켜진다.
    REQUIRE(bench.Run(editor::StaticMeshAddBoxCollisionCommand));
    bench.scene.boxDoc->SetReadOnly(true);
    const OpenMenu readOnly(bench);
    for (const StringView row : rows) {
        const bool allowed = row == StringView("Copy Selected Collision") ||
                             row == StringView("Auto Convex Collision") ||
                             row == StringView("Find Source");
        CHECK(readOnly.IsEnabled(row) == allowed);
    }

    bench.scene.boxDoc->SetReadOnly(false);
}

// 클립보드에 충돌 글이 아닌 것이 있으면 붙이지 않는다.
TEST(MeshCollisionCommands_Clipboard) {
    CommandBench bench;
    REQUIRE(bench.ready);
    REQUIRE(TestClipboard().TryAssign("{\"other\":1}"));
    CHECK(!bench.list->IsEnabled(editor::StaticMeshPasteCollisionCommand));
    bench.window->Collision()->Paste();
    CHECK(bench.Shapes() == 0u && bench.host.notices == 0u);

    REQUIRE(bench.Run(editor::StaticMeshAddCapsuleCollisionCommand));
    REQUIRE(bench.Run(editor::StaticMeshCopyCollisionCommand));
    CHECK(bench.list->IsEnabled(editor::StaticMeshPasteCollisionCommand));
    REQUIRE(bench.Run(editor::StaticMeshPasteCollisionCommand));
    CHECK(bench.Shapes() == 2u);
}

// 상자 바꾸기는 묻고, 그러라고 할 때만, 묻는 동안 메시가 바뀌지 않았을 때만 한다.
TEST(MeshCollisionCommands_ConvertBoxesAsks) {
    CommandBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.Run(editor::StaticMeshAddBoxCollisionCommand));
    REQUIRE(bench.Run(editor::StaticMeshConvertBoxesCommand));
    CHECK(bench.asks == 1u && bench.Boxes() == 1u);
    CHECK(bench.question.View() == "Are you sure you want to convert all box collision?");
    bench.pending.Execute(false);
    CHECK(bench.Boxes() == 1u);

    REQUIRE(bench.Run(editor::StaticMeshConvertBoxesCommand));
    REQUIRE(bench.Run(editor::StaticMeshAddBoxCollisionCommand));
    bench.pending.Execute(true);
    CHECK(bench.asks == 2u && bench.Boxes() == 2u);

    REQUIRE(bench.Run(editor::StaticMeshConvertBoxesCommand));
    bench.pending.Execute(true);
    CHECK(bench.asks == 3u && bench.Boxes() == 0u && bench.Shapes() == 2u);

    // 묻는 동안 창을 닫으면 답은 아무 일도 하지 않는다.
    REQUIRE(bench.Run(editor::StaticMeshAddBoxCollisionCommand));
    REQUIRE(bench.Run(editor::StaticMeshConvertBoxesCommand));
    bench.window->Release();
    bench.pending.Execute(true);
    CHECK(bench.Boxes() == 1u);
}

// 에셋 창에서 이 메시가 아닌 정적 메시 하나만 골랐을 때 그 충돌을 가져온다.
TEST(MeshCollisionCommands_CopyFromSelected) {
    CommandBench bench;
    REQUIRE(bench.ready);
    Scene& scene = bench.scene;
    REQUIRE(scene.Create("/Game/Crate", ObjectTypeIdOf<StaticMesh>(), CrateId));
    {
        const ObjectHandle crate = RepresentativeOf(scene.assets.session.Packages(), CrateId);
        auto borrowed = scene.Registry().ResolveForWrite<StaticMesh>(scene.Access(), crate);
        REQUIRE(borrowed);
        auto value = borrowed.Value().Get();
        REQUIRE(value);
        REQUIRE(value.Value()->simpleCollision.spheres.TryPushBack(CollisionSphere{}));
    }

    const Guid command = editor::StaticMeshCopyCollisionFromSelectedCommand;
    CHECK(!bench.list->IsEnabled(command));
    struct Pick {
        uint64 first;
        uint64 second;
        bool allowed;
    };

    const Pick picks[] = {{BoxId, 0, false},
                          {BodyId, 0, false},
                          {RedId, 0, false},
                          {CrateId, BoxId, false},
                          {CrateId, 0, true}};
    for (const Pick& pick : picks) {
        bench.picked.picked.Clear();
        REQUIRE(bench.picked.picked.TryPushBack(FixedId(pick.first)));
        if (pick.second != 0) {
            REQUIRE(bench.picked.picked.TryPushBack(FixedId(pick.second)));
        }

        CHECK(bench.list->IsEnabled(command) == pick.allowed);
    }

    REQUIRE(bench.Run(command));
    CHECK(bench.Shapes() == 1u && bench.Boxes() == 0u);
    CHECK(scene.boxDoc->History().NextUndoTitle() == "Copy Collision from Selected Static Mesh");
}

// 탭은 닫힌 채 있고, Auto Convex Collision이 Details 아래에 연다. 내용은 한 번만 만든다.
TEST(MeshCollisionCommands_AutoConvexOpensTab) {
    CommandBench bench;
    REQUIRE(bench.ready);
    ui::DockManager& docks = *bench.window->Docks();
    const StringView tab = editor::StaticMeshEditorConvexDecompositionTab;
    CHECK(!docks.IsOpen(tab) && bench.window->Collision()->Decomposition()->Panel() == nullptr);
    REQUIRE(bench.Run(editor::StaticMeshAutoConvexCommand));
    // 따로 된 묶음이라 Details도 그대로 보인다.
    CHECK(docks.IsActive(tab) && docks.IsActive(editor::StaticMeshEditorDetailsTab));
    const editor::ConvexDecompositionPanel* panel =
        bench.window->Collision()->Decomposition()->Panel();
    REQUIRE(panel != nullptr);
    REQUIRE(docks.CloseTab(tab));
    REQUIRE(bench.Run(editor::StaticMeshAutoConvexCommand));
    CHECK(docks.IsActive(tab) && bench.window->Collision()->Decomposition()->Panel() == panel);
    // 나누기를 누르기 전에는 worker가 없다.
    CHECK(!bench.worker.IsStarted());
}

// worker를 주지 않은 창과 스킨 메시 창에는 충돌 도구가 없다.
TEST(MeshCollisionCommands_WindowWithoutTools) {
    CommandBench bench;
    REQUIRE(bench.ready);
    for (const bool skeletal : {false, true}) {
        editor::AssetEditorArgs args;
        args.details.allocator = &bench.scene.allocator;
        args.details.document = skeletal ? bench.scene.bodyDoc : bench.scene.boxDoc;
        args.details.commands = &bench.scene.commands;
        args.details.object = skeletal ? bench.scene.body : bench.scene.box;
        args.details.shaper = bench.scene.shaper;
        args.details.assets = &bench.scene.assets.session;
        MeshEditorWindow window(bench.scene.allocator);
        REQUIRE(window.Build({.kind = skeletal ? MeshEditorKind::Skeletal : MeshEditorKind::Static,
                              .editor = &args,
                              .extensions = &bench.extensions,
                              .collisionWorker = skeletal ? &bench.worker : nullptr}));
        CHECK(window.Collision() == nullptr);
        CHECK(!window.Docks()->OpenTab(editor::StaticMeshEditorConvexDecompositionTab));
        window.Release();
    }
}

} // namespace mesh_collision_commands_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
