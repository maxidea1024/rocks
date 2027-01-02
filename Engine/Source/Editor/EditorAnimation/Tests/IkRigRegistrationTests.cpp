#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Preview/AnimationSkeletonPreferences.h"
#include "../Private/Rig/IkRigRegistration.h"
#include "../Private/Rig/IkRigWindow.h"
#include "../Private/Rig/Solvers/IkRigSolverStack.h"
#include "AnimationEditorShellTestBench.h"
#include "IkRigEditsTestBench.h"

#include <EditorAnimation/IkRigEditorIds.h>
#include <EditorBackend/GraphEditing/GraphEditing.h>
#include <EditorFramework/Menus/MenuFillContext.h>
#include <EditorFramework/Shell/AssetCategory.h>
#include <EditorFramework/Shell/AssetEditorMenuContext.h>
#include <ToolElements/Docking/DockManager.h>
#include <ToolElements/ToolBars/ToolBar.h>
#include <ToolElements/ToolBars/ToolBarBlock.h>
#include <ToolElements/ToolBars/ToolBarBuilder.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Lists/ListView.h>

#include <Base/InitializerList.h>

// IK Rig 편집기의 등록과 창의 시험이다(Docs/Design/IkRig 6.6·6.12절).
namespace ik_rig_registration_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor::ik_rig_edits_test_support;
using namespace rocks::editor::animation_editor_shell_test_support;

namespace {

// viewport와 그 모듈 없이 여는 창이다.
struct RigShell : EditorShellBench<RigBench, RigId> {
    RigShell() noexcept
        : graphs(screen.allocator, *assets.editing, assets.documents),
          registration(screen.allocator) {
        ready = ready && registration.Register(Shell(), {});
    }

    IkRigRegistration::Shell Shell() noexcept {
        return {.extensions = extensions,
                .kinds = kinds,
                .commands = shell.commands,
                .menus = menus,
                .notifications = notifications,
                .skeletons = preferences,
                .platform = BlendWindowBench::Clipboard()};
    }

    AssetEditorArgs Args() noexcept {
        AssetEditorArgs args = EditorArgs();
        args.graphs = &graphs;
        return args;
    }

    AnimationSkeletonPreferences preferences;
    GraphEditing graphs;
    IkRigRegistration registration;
};

} // namespace

TEST(EditorAnimation_IkRigRegistration_AddsTheKindAndTheEditor) {
    RigShell bench;
    REQUIRE(bench.ready);
    const TypeId type = ObjectTypeIdOf<IkRig>();
    const AssetKindDesc* const kind = bench.kinds.FindExact(type);
    REQUIRE(kind != nullptr);
    CHECK(kind->displayName.SourcePattern() == "IK Rig");
    CHECK(kind->categories == AssetCategoryBit(AssetCategory::Animation));
    REQUIRE(bench.kinds.Creations().Size() == 1);
    const AssetCreationDesc& creation = bench.kinds.Creations()[0].desc;
    CHECK(creation.type == type && creation.create.IsBound() && !creation.begin.IsBound());
    CHECK(creation.defaultName == "IK_NewIKRig");
    CHECK(creation.createSection.SourcePattern() == "Retargeting");
    CHECK(bench.extensions.AssetEditorName(type) == IkRigEditorName);
    const ui::CommandSet* const set = bench.shell.commands.FindSet(IkRigEditorCommandSetName);
    REQUIRE(set != nullptr);
    // UE처럼 rig의 명령에는 단축키가 없다.
    for (const Guid& id : {IkRigResetCommand, IkRigAutoChainsCommand, IkRigAutoIkCommand,
                           IkRigAssetSettingsCommand}) {
        const ui::CommandInfo* const command = set->Find(id);
        REQUIRE(command != nullptr);
        CHECK(command->defaults.primary == ui::KeyChord{});
    }

    // 재생 명령도 같은 셋에 있다.
    CHECK(set->Commands().Size() > 4);

    CHECK(bench.registration.Register(bench.Shell(), {}).Error() == ErrorCode::AlreadyExists);
    bench.registration.Release();
    CHECK(bench.kinds.FindExact(type) == nullptr && bench.kinds.Creations().IsEmpty());
    CHECK(bench.extensions.AssetEditorName(type).IsEmpty());
    REQUIRE(bench.registration.Register(bench.Shell(), {}));
}

TEST(EditorAnimation_IkRigWindow_FollowsTheSelectionAndStopsAfterRelease) {
    RigShell bench;
    REQUIRE(bench.ready);
    const AssetEditorArgs args = bench.Args();
    auto made = bench.extensions.MakeAssetEditor(ObjectTypeIdOf<IkRig>(), args);
    REQUIRE(made);
    AssetEditorContent content = Move(made.Value());
    REQUIRE(content.docks && content.release.IsBound() && content.toolBarEnd);
    CHECK(content.docks->IsOpen(IkRigDetailsTab) && content.docks->IsOpen(IkRigOutputLogTab));
    CHECK(content.docks->IsOpen(IkRigViewportTab) && content.docks->IsOpen(IkRigAssetBrowserTab));
    CHECK(content.docks->IsOpen(IkRigHierarchyTab) && content.docks->IsOpen(IkRigSolverStackTab));
    CHECK(content.docks->IsOpen(IkRigRetargetingTab));
    // viewport 모듈이 없으면 조명 설정 탭도 없다.
    CHECK(!content.docks->IsOpen(IkRigPreviewSceneTab));
    const SharedPtr<IkRigWindow> window = bench.registration.FindWindow(content.docks.Get());
    REQUIRE(window && content.commands == window->Commands());

    // 솔버를 고르면 그 객체를, Asset Settings를 누르면 다시 에셋을 보인다.
    const ObjectHandle solver = bench.assets.AddSolver<LimbIkSolverDefinition>();
    window->Update();
    REQUIRE(window->State().Selection().SetSolvers(Span<const ObjectHandle>(&solver, 1)));
    window->Update();
    CHECK(bench.retargets == 1 && bench.shownObjects == 1);
    REQUIRE(window->SolverStack() != nullptr && window->Chains() != nullptr);
    CHECK(window->SolverStack()->List()->SelectedKeys().Size() == 1);
    REQUIRE(content.commands->Execute(IkRigAssetSettingsCommand));
    window->Update();
    CHECK(bench.retargets == 2 && bench.shownObjects == 0);

    // 메시가 없어도 눌리고 까닭을 알린다.
    REQUIRE(content.commands->Execute(IkRigAutoChainsCommand));
    CHECK(bench.window.notices == 1);
    CHECK(bench.window.state == ui::NotificationCompletionState::Fail);

    content.release.Execute();
    CHECK(bench.detailsReleased == 1);
    CHECK(!bench.registration.FindWindow(content.docks.Get()));
    CHECK(!content.commands->Execute(IkRigAutoChainsCommand));
    window->Update();
    CHECK(bench.window.notices == 1);

    AssetEditorArgs broken = bench.Args();
    broken.details.document = nullptr;
    CHECK(bench.extensions.MakeAssetEditor(ObjectTypeIdOf<IkRig>(), broken).Error() ==
          ErrorCode::InvalidArgument);
}

TEST(EditorAnimation_IkRigWindow_FillsItsOwnToolBar) {
    RigShell bench;
    REQUIRE(bench.ready);
    const AssetEditorArgs args = bench.Args();
    auto made = bench.extensions.MakeAssetEditor(ObjectTypeIdOf<IkRig>(), args);
    REQUIRE(made);
    AssetEditorContent content = Move(made.Value());
    REQUIRE(bench.root->TryAddChild(content.element) && bench.screen.Paint());
    auto host = bench.menus.CreateOwner("Test.Host", {});
    REQUIRE(host);
    REQUIRE(bench.menus.RegisterMenu(host.Value(), IkRigEditorToolBarName,
                                     {.kind = MenuKind::ToolBar}));
    AssetEditorMenuContext editor;
    editor.docks = content.docks.Get();
    MenuFillContext context;
    REQUIRE(context.Add(editor));
    ui::ToolBarBuilder bar(bench.screen.allocator, bench.screen.MakeShaper(), {},
                           ui::ToolBarKind::Slim);
    REQUIRE(bench.menus.FillToolBar(IkRigEditorToolBarName, bar, context));
    auto toolBar = bar.MakeToolBar();
    REQUIRE(toolBar);
    const StringView names[] = {"Reset", "Auto Create Retarget Chains", "Auto Create IK"};
    usize named = 0;
    for (usize index = 0; index < toolBar.Value()->BlockCount(); ++index) {
        const Text& label = toolBar.Value()->BlockAt(index)->label;
        if (!label.IsEmpty()) {
            REQUIRE(named < 3);
            CHECK(label.SourcePattern() == names[named]);
            ++named;
        }
    }

    CHECK(named == 3);
    content.release.Execute();
    CHECK(bench.root->RemoveChild(*content.element));
}

} // namespace ik_rig_registration_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
