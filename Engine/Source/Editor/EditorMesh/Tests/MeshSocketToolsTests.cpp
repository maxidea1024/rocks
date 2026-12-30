#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Collision/CollisionWorker.h"
#include "../Private/Collision/MeshCollisionTools.h"
#include "../Private/MeshEditorWindow.h"
#include "../Private/Sockets/MeshSocketMenus.h"
#include "../Private/Sockets/MeshSocketTools.h"
#include "../Private/Sockets/SocketList.h"
#include "../Private/Sockets/SocketListRow.h"
#include "../Private/Sockets/SocketManagerPanel.h"
#include "../Private/Sockets/SocketManagerTab.h"
#include "GenericCommandsTestSupport.h"
#include "MeshCollisionTestSupport.h"
#include "MeshEditorWindowTestSupport.h"
#include "MeshSocketTestSupport.h"

#include <EditorFramework/Menus/MenuFillContext.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Shell/AssetEditorExtension.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EditorMesh/MeshEditorIds.h>
#include <ToolElements/Controls/InlineEditableText.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Menus/MenuRow.h>
#include <UiFramework/Text/PlainLabel.h>

// 정적 메시 창의 소켓 도구 시험이다(Docs/Design/MeshEditor 16.5절 7–9): 소켓과 충돌 형상을 함께
// 다루는 공용 편집 명령, Edit 메뉴, 탭의 기본 배치, 창을 닫은 뒤.
namespace mesh_socket_tools_tests_file {

using namespace rocks;
using namespace mesh_details_test;
using editor::CollisionWorker;
using editor::MeshCollisionEditing;
using editor::MeshEditorKind;
using editor::MeshEditorWindow;
using editor::MeshSocketEditing;
using editor::MeshSocketTools;
using mesh_editor_window_test::EmptyDetails;
using mesh_editor_window_test::GenericCommands;
using mesh_import_flow_test::RecordingWindow;

namespace {

const StringView SocketTab = editor::StaticMeshEditorSocketManagerTab;

// 소켓 셋과 상자 메시가 있는 정적 메시 창이다. generic이 거짓이면 셸에 Generic 셋이 없다.
struct ToolBench {
    explicit ToolBench(bool generic = true) noexcept
        : host(scene.allocator, ""), worker(scene.allocator), extensions(scene.allocator),
          bindings(scene.allocator), shell(scene.allocator), noCommands(scene.allocator) {
        auto details = extensions.RegisterAssetDetails(EmptyDetails(scene.allocator));
        auto made = SharedPtr<MeshEditorWindow>::TryMake(scene.allocator, scene.allocator);
        if (!scene.ready || !shell.ready || !details || !made ||
            !mesh_collision_test::PutBoxes(scene, true) || !mesh_socket_test::PutSockets(scene)) {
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
        args.bindings = &bindings;
        args.window = &host;
        if (!made.Value()->Build({.kind = MeshEditorKind::Static,
                                  .editor = &args,
                                  .extensions = &extensions,
                                  .commands = generic ? &shell.commands : &noCommands,
                                  .collisionWorker = &worker}) ||
            made.Value()->Sockets() == nullptr || made.Value()->Collision() == nullptr) {
            return;
        }

        window = Move(made.Value());
        window->Collision()->SetPlatform(ui::Platform{.readClipboardText = &ReadTestClipboard,
                                                      .writeClipboardText = &WriteTestClipboard});
        ready = TestClipboard().TryAssign("").IsOk();
    }

    ~ToolBench() noexcept {
        if (window) {
            window->Release();
        }
    }

    // 같은 셸에서 연 스킨 메시 창이다. 부른 쪽이 Release한다.
    SharedPtr<MeshEditorWindow> BuildSkinned() noexcept {
        auto made = SharedPtr<MeshEditorWindow>::TryMake(scene.allocator, scene.allocator);
        editor::AssetEditorArgs args;
        args.details.allocator = &scene.allocator;
        args.details.document = scene.bodyDoc;
        args.details.commands = &scene.commands;
        args.details.object = scene.body;
        args.details.shaper = scene.shaper;
        args.details.assets = &scene.assets.session;
        args.bindings = &bindings;
        args.window = &host;
        const bool built = made && made.Value()
                                       ->Build({.kind = MeshEditorKind::Skeletal,
                                                .editor = &args,
                                                .extensions = &extensions,
                                                .commands = &shell.commands})
                                       .IsOk();
        return built ? Move(made.Value()) : SharedPtr<MeshEditorWindow>{};
    }

    MeshSocketTools& Tools() noexcept {
        return *window->Sockets();
    }

    MeshSocketEditing& Sockets() noexcept {
        return Tools().Editing();
    }

    MeshCollisionEditing& Shapes() noexcept {
        return window->Collision()->Editing();
    }

    bool Run(Guid command) noexcept {
        return Tools().Commands()->Execute(command);
    }

    bool IsEnabled(Guid command) noexcept {
        return Tools().Commands()->IsEnabled(command);
    }

    bool SelectSockets(Span<const uint32> sockets) noexcept {
        Array<uint32> next(scene.allocator);
        const bool copied = next.TryAppend(sockets).IsOk();
        Sockets().State().Select(Move(next));
        return copied;
    }

    usize SocketCount() noexcept {
        return Sockets().State().Entries().Size();
    }

    usize BoxCount() noexcept {
        usize count = 0;
        CHECK(scene.ReadBox([&count](const StaticMesh& mesh) noexcept {
            count = mesh.simpleCollision.boxes.Size();
            return true;
        }));
        return count;
    }

    usize UndoCount() noexcept {
        return scene.boxDoc->History().UndoCount();
    }

    Scene scene;
    RecordingWindow host;
    CollisionWorker worker;
    editor::ShellExtensions extensions;
    ui::BindingManager bindings;
    GenericCommands shell;
    editor::EditorCommands noCommands;
    editor::ShellExtensionToken token;
    SharedPtr<MeshEditorWindow> window;
    bool ready = false;
};

} // namespace

// 명령은 고른 것이 있을 때 켜진다. 소켓을 고르면 고른 형상이 비고, 형상을 고른 뒤 소켓도 남아
// 있으면 지우기와 복제가 둘 다에 저마다 실행 취소 하나씩 한다.
TEST(MeshSocketTools_Commands) {
    ToolBench bench;
    REQUIRE(bench.ready);
    const Guid all[] = {editor::GenericDeleteCommand, editor::GenericDuplicateCommand,
                        editor::GenericCopyCommand, editor::GenericPasteCommand,
                        editor::GenericRenameCommand};
    for (const Guid& command : all) {
        CHECK(bench.Tools().Commands()->IsMapped(command) && !bench.IsEnabled(command));
    }

    REQUIRE(bench.Shapes().AddShape(SimpleCollisionShapeKind::Box));
    CHECK(bench.IsEnabled(editor::GenericDeleteCommand) &&
          bench.IsEnabled(editor::GenericDuplicateCommand) &&
          bench.IsEnabled(editor::GenericCopyCommand) &&
          !bench.IsEnabled(editor::GenericRenameCommand));
    REQUIRE(bench.Run(editor::GenericCopyCommand));
    CHECK(bench.IsEnabled(editor::GenericPasteCommand));
    REQUIRE(bench.Run(editor::GenericPasteCommand));
    CHECK(bench.BoxCount() == 2u);

    const uint32 pair[] = {0, 2};
    REQUIRE(bench.SelectSockets(pair));
    CHECK(bench.Shapes().State().Selected().IsEmpty());
    CHECK(!bench.IsEnabled(editor::GenericCopyCommand) &&
          !bench.IsEnabled(editor::GenericRenameCommand) &&
          bench.IsEnabled(editor::GenericDeleteCommand));

    // 형상을 고르는 것은 소켓을 비우지 않는다.
    REQUIRE(bench.Shapes().AddShape(SimpleCollisionShapeKind::Box));
    CHECK(bench.BoxCount() == 3u && bench.Sockets().State().Selected().Size() == 2u);
    usize records = bench.UndoCount();
    REQUIRE(bench.Run(editor::GenericDuplicateCommand));
    CHECK(bench.SocketCount() == 5u && bench.BoxCount() == 4u && bench.UndoCount() == records + 2);
    CHECK(bench.Sockets().State().Selected().Size() == 2u &&
          bench.Shapes().State().Selected().IsEmpty());

    REQUIRE(bench.Shapes().AddShape(SimpleCollisionShapeKind::Box));
    records = bench.UndoCount();
    REQUIRE(bench.Run(editor::GenericDeleteCommand));
    CHECK(bench.SocketCount() == 3u && bench.BoxCount() == 4u && bench.UndoCount() == records + 2);
    CHECK(!bench.IsEnabled(editor::GenericDeleteCommand));

    // 읽기 전용이면 복사만 된다.
    REQUIRE(bench.SelectSockets(Span<const uint32>(pair, 1)));
    REQUIRE(bench.Shapes().AddShape(SimpleCollisionShapeKind::Box));
    bench.scene.boxDoc->SetReadOnly(true);
    for (const Guid& command : all) {
        CHECK(bench.IsEnabled(command) == (command == editor::GenericCopyCommand));
    }

    bench.scene.boxDoc->SetReadOnly(false);
    CHECK(bench.host.notices == 0u);
}

// 탭은 세부의 뒤쪽에 열려 있다. 이름 바꾸기 명령은 탭을 앞으로 가져오고, 닫혀 있으면 연다. 닫았다
// 열어도 같은 내용이다.
TEST(MeshSocketTools_TabAndRename) {
    ToolBench bench;
    REQUIRE(bench.ready);
    const SharedPtr<ui::DockManager>& docks = bench.window->Docks();
    CHECK(docks->IsOpen(SocketTab) && !docks->IsActive(SocketTab) &&
          docks->IsActive(editor::StaticMeshEditorDetailsTab));

    ui::Application app(bench.scene.allocator);
    auto root = SharedPtr<ui::Overlay>::TryMake(bench.scene.allocator, bench.scene.allocator);
    REQUIRE(root && root.Value()->TryAddChild(docks));
    app.SetRoot(root.Value());
    const auto frames = [&app]() noexcept {
        for (uint32 frame = 0; frame < 4; ++frame) {
            app.BeginFrame();
            CHECK(app.PrepareLayout(ui::Geometry::Root(Vec2(1000, 600), {}), SectionTestDpi));
        }
    };
    frames();

    const uint32 grip[] = {1};
    REQUIRE(bench.SelectSockets(grip));
    CHECK(bench.IsEnabled(editor::GenericRenameCommand));
    REQUIRE(bench.Run(editor::GenericRenameCommand));
    frames();
    CHECK(docks->IsActive(SocketTab));
    const editor::SocketManagerPanel* panel = bench.Tools().Tab()->Panel();
    REQUIRE(panel != nullptr);
    const editor::SocketListRow* row = panel->List()->FindRow(1);
    REQUIRE(row != nullptr);
    CHECK(row->Editor()->IsInEditMode());

    REQUIRE(docks->CloseTab(SocketTab));
    frames();
    CHECK(!docks->IsOpen(SocketTab));
    REQUIRE(bench.Run(editor::GenericRenameCommand));
    frames();
    CHECK(docks->IsActive(SocketTab) && bench.Tools().Tab()->Panel() == panel);
    row = panel->List()->FindRow(1);
    REQUIRE(row != nullptr);
    CHECK(row->Editor()->IsInEditMode());
    app.SetRoot({});
    app.Shutdown();
}

// Edit 메뉴의 "Sockets" 묶음이다: Delete Socket, Duplicate Socket. 창이 준 명령 목록에서 찾는다.
TEST(MeshSocketTools_EditMenu) {
    ToolBench bench;
    REQUIRE(bench.ready);
    Allocator& allocator = bench.scene.allocator;
    editor::MenuRegistry menus(allocator);
    auto owner = menus.CreateOwner("Test");
    REQUIRE(owner);
    REQUIRE(editor::RegisterMeshSocketMenus(menus, owner.Value()));
    REQUIRE(menus.RegisterMenu(owner.Value(), editor::StaticMeshEditorEditMenuName));

    ui::Application app(allocator);
    auto overlay = SharedPtr<ui::Overlay>::TryMake(allocator, allocator);
    REQUIRE(overlay);
    app.SetRoot(overlay.Value());
    Allocator* labels = &allocator;
    const auto open = [&]() noexcept -> SharedPtr<ui::MenuPanel> {
        auto context = SharedPtr<ui::MenuContext>::TryMake(
            allocator, allocator, app,
            ui::MenuLabelFactory::CreateLambda(
                [labels, shaper = bench.scene.shaper](const Text& text,
                                                      const ui::FontStyle& style) noexcept {
                    return ui::MakeStyledLabel(*labels, shaper, text, style);
                }));
        editor::MenuFillContext fill;
        if (!context || !fill.AddCommands(*bench.Tools().Commands())) {
            return {};
        }

        ui::MenuBuilder builder(context.Value(), nullptr);
        if (!menus.Fill(editor::StaticMeshEditorEditMenuName, builder, fill)) {
            return {};
        }

        auto made = builder.MakePanel();
        return made ? made.Value() : SharedPtr<ui::MenuPanel>{};
    };
    const auto rowAt = [](const ui::MenuPanel& panel, usize index) noexcept -> ui::MenuRow* {
        for (usize at = 0; at < panel.ChildCount(); ++at) {
            auto* row = ui::ElementCast<ui::MenuRow>(panel.ChildAt(at));
            if (row != nullptr && index-- == 0) {
                return row;
            }
        }

        return nullptr;
    };

    {
        const SharedPtr<ui::MenuPanel> panel = open();
        REQUIRE(panel);
        REQUIRE(rowAt(*panel, 0) != nullptr && rowAt(*panel, 1) != nullptr);
        CHECK(rowAt(*panel, 0)->LabelText() == "Delete Socket" && !rowAt(*panel, 0)->IsEnabled());
        CHECK(rowAt(*panel, 1)->LabelText() == "Duplicate Socket" &&
              !rowAt(*panel, 1)->IsEnabled());
        CHECK(rowAt(*panel, 2) == nullptr);
    }

    const uint32 muzzle[] = {0};
    REQUIRE(bench.SelectSockets(muzzle));
    const SharedPtr<ui::MenuPanel> panel = open();
    REQUIRE(panel && rowAt(*panel, 1) != nullptr && rowAt(*panel, 1)->IsEnabled());
    rowAt(*panel, 1)->Invoke();
    CHECK(bench.SocketCount() == 4u);
    app.SetRoot({});
    app.Shutdown();
}

// 셸에 Generic 셋이 없으면 Warning을 남기고 명령 없이 연다. 창 내용을 놓으면 명령은 모두 꺼지고
// 문서를 따라가지 않는다. 스킨 메시 창에는 소켓 도구가 없다.
TEST(MeshSocketTools_Lifetime) {
    {
        WarningCapture warnings;
        ToolBench without(false);
        REQUIRE(without.ready);
        // viewport도 없는 명령 셋을 하나 알린다.
        CHECK(warnings.Take() == 2u);
        CHECK(!without.Tools().Commands());
        CHECK(without.Sockets().Create() && without.SocketCount() == 4u);
    }

    ToolBench bench;
    REQUIRE(bench.ready);
    const uint32 muzzle[] = {0};
    REQUIRE(bench.SelectSockets(muzzle));
    const SharedPtr<ui::CommandList> commands = bench.Tools().Commands();
    // 창이 도구를 놓은 뒤에도 편집을 본다.
    const SharedPtr<MeshSocketTools> tools = bench.Tools().SharedFromThis();
    CHECK(commands->IsEnabled(editor::GenericDeleteCommand));
    bench.window->Release();
    CHECK(bench.window->Sockets() == nullptr);
    CHECK(!commands->IsEnabled(editor::GenericDeleteCommand) &&
          !commands->Execute(editor::GenericRenameCommand));
    REQUIRE(mesh_socket_test::PutSockets(bench.scene));
    CHECK(tools->Editing().State().Entries().IsEmpty());
    bench.window.Reset();
    CHECK(!commands->IsEnabled(editor::GenericDeleteCommand) &&
          !commands->Execute(editor::GenericDeleteCommand));

    const SharedPtr<MeshEditorWindow> skinned = bench.BuildSkinned();
    REQUIRE(skinned);
    CHECK(skinned->Sockets() == nullptr);
    skinned->Release();
}

} // namespace mesh_socket_tools_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
