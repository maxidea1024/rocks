#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "IkRigWindow.h"

#include "../EditorAnimationLog.h"
#include "../SelfCheckAssets.h"
#include "Chains/IkRigChainPanel.h"
#include "Hierarchy/IkRigHierarchyCommands.h"
#include "Hierarchy/IkRigHierarchyPanel.h"
#include "Hierarchy/IkRigTree.h"
#include "Hierarchy/IkRigTreeSource.h"
#include "IkRigActions.h"
#include "IkRigBoneSource.h"
#include "IkRigCommands.h"
#include "IkRigDetails.h"
#include "IkRigEdits.h"
#include "Preview/IkRigPreview.h"
#include "Solvers/IkRigSolverStack.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorAnimation/IkRigEditorIds.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/GraphEditing/GraphEditing.h>
#include <EditorFramework/MessageLog/MessageLogListView.h>
#include <EditorFramework/Panels/PanelIcons.h>
#include <EditorFramework/Shell/AssetEditorWindow.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <Localization/Loc.h>
#include <Localization/TextContext.h>
#include <ToolElements/Docking/DockManager.h>
#include <ToolElements/Docking/DockTabSpawners.h>
#include <ToolElements/ToolBars/ToolBar.h>
#include <ToolElements/ToolBars/ToolBarBuilder.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Application/UiTimer.h>
#include <UiFramework/Notifications/NotificationInfo.h>

namespace rocks::editor {

namespace ik_rig_window {

// 오른쪽 기둥의 몫, 그 뒤에 나눈 왼쪽 기둥의 몫, 오른쪽에서 Asset Browser의 몫, 가운데에서 Output
// Log의 몫, 왼쪽에서 Solver Stack의 몫이다. UE가 적은 비율(0.2 : 0.8 : 0.2, 0.6 : 0.6, 0.6 : 0.2,
// 0.6 : 0.4)이다.
constexpr float DetailsShare = 0.2f;
constexpr float HierarchyShare = 0.2f / 1.2f;
constexpr float SolverStackShare = 0.4f;
constexpr float AssetBrowserShare = 0.5f;
constexpr float OutputLogShare = 0.25f;
// 까닭을 읽을 만큼 알림을 둔다(초).
constexpr float FailureSeconds = 5.0f;
constexpr TextLiteral ViewportText = Loc("IkRigEditor.Tab.Viewport", "Viewport");
constexpr TextLiteral AssetBrowserText = Loc("IkRigEditor.Tab.AssetBrowser", "Asset Browser");
constexpr TextLiteral HierarchyText = Loc("IkRigEditor.Tab.Hierarchy", "Hierarchy");
constexpr TextLiteral SolverStackText = Loc("IkRigEditor.Tab.SolverStack", "Solver Stack");
constexpr TextLiteral RetargetingText = Loc("IkRigEditor.Tab.Retargeting", "IK Retargeting");
constexpr TextLiteral DetailsText = Loc("IkRigEditor.Tab.Details", "Details");
constexpr TextLiteral OutputLogText = Loc("IkRigEditor.Tab.OutputLog", "IK Rig Output Log");
constexpr TextLiteral NoMessagesText =
    Loc("IkRigEditor.OutputLog.Empty", "No messages for this IK rig.");
constexpr TextLiteral EditFailedText =
    Loc("IkRigEditor.Edit.NotChanged", "The IK rig was not changed");
constexpr TextLiteral ReadOnlyText = Loc("IkRigEditor.Edit.ReadOnly", "The asset is read only.");
constexpr TextLiteral BusyText =
    Loc("IkRigEditor.Edit.Busy", "Another change to the asset has not finished yet.");
constexpr ui::VectorImageKey AutoChainsIcon =
    ui::VectorImageKey::FromPath("IkRigEditor/AutoChains");
constexpr ui::VectorImageKey AutoIkIcon = ui::VectorImageKey::FromPath("IkRigEditor/AutoIk");
constexpr ui::VectorImageKey HierarchyIcon = ui::VectorImageKey::FromPath("IkRigEditor/Hierarchy");
constexpr ui::VectorImageKey SolverStackIcon =
    ui::VectorImageKey::FromPath("IkRigEditor/SolverStack");
constexpr ui::VectorImageKey RetargetingIcon =
    ui::VectorImageKey::FromPath("IkRigEditor/Retargeting");

Text ReasonText(ErrorCode error) noexcept {
    return error == ErrorCode::PermissionDenied ? Text(ReadOnlyText)
           : error == ErrorCode::Busy           ? Text(BusyText)
                                                : Text::FromValue(ErrorCodeName(error));
}

TextContextSnapshot CurrentTextContext() noexcept {
    const TextContextProvider* const provider = DefaultTextContextProvider();
    return provider != nullptr ? provider->Acquire() : TextContextSnapshot::Source();
}

} // namespace ik_rig_window

IkRigWindow::IkRigWindow(Allocator& allocator) noexcept
    : allocator_(allocator), state_(allocator, ik_rig_window::CurrentTextContext()),
      goalDrag_(allocator), cells_(allocator), add_(allocator) {
}

IkRigWindow::~IkRigWindow() noexcept {
    Release();
}

Result<void> IkRigWindow::Build(const IkRigWindowArgs& args) noexcept {
    if (args.editor == nullptr || args.extensions == nullptr ||
        args.editor->details.document == nullptr || args.editor->details.commands == nullptr ||
        args.editor->details.assets == nullptr || args.editor->details.object.IsNull() ||
        !args.editor->details.shaper || args.editor->bindings == nullptr ||
        args.editor->graphs == nullptr || !args.commandSet) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const AssetDetailsArgs& details = args.editor->details;
    shaper_ = details.shaper;
    window_ = args.editor->window;
    assets_ = details.assets;
    textRevision_ = ik_rig_window::CurrentTextContext().Revision();
    const IkRigRecordArgs record{.document = details.document,
                                 .commands = details.commands,
                                 .packages = &details.assets->Packages(),
                                 .rig = details.object};
    auto edits = UniquePtr<IkRigEdits>::TryMake(allocator_, record);
    Result<void> built = edits ? state_.Start(record) : Result<void>::Failure(edits.Error());
    if (built) {
        edits_ = Move(edits.Value());
        edits_->SetOnFailed(
            IkRigEdits::FailedHandler::CreateRaw(this, &IkRigWindow::NotifyEditFailed));
        goalDrag_.Start({.state = &state_, .edits = edits_.Get()});
        built = BuildDetails(args);
    }

    built = built ? BuildMessages(args) : Move(built);
    built = built ? BuildActions() : Move(built);
    built = built ? BuildPreview(args) : Move(built);
    built = built ? BuildCommands(args) : Move(built);
    built = built ? preview_->Connect(commands_) : Move(built);
    built = built ? BuildAnimations(args) : Move(built);
    built = built ? BuildAdding(args) : Move(built);
    built = built ? BuildHierarchy(args) : Move(built);
    built = built ? BuildLists(args) : Move(built);
    built = built ? BuildDocks(args) : Move(built);
    if (!built) {
        Release();
    }

    return built;
}

Result<void> IkRigWindow::BuildDetails(const IkRigWindowArgs& args) noexcept {
    const AssetDetailsArgs& details = args.editor->details;
    auto layout = SharedPtr<IkRigDetails>::TryMake(allocator_, allocator_);
    if (!layout) {
        return Result<void>::Failure(layout.Error());
    }

    details_ = Move(layout.Value());
    if (auto started = details_->Start({.state = &state_,
                                        .edits = edits_.Get(),
                                        .cells = &cells_,
                                        .drag = &goalDrag_,
                                        .documents = &args.editor->graphs->Documents()});
        !started) {
        return started;
    }

    AssetDetailsArgs shown;
    shown.allocator = details.allocator;
    shown.document = details.document;
    shown.commands = details.commands;
    shown.object = details.object;
    shown.assets = details.assets;
    shown.browsing = details.browsing;
    shown.kinds = details.kinds;
    shown.thumbnails = details.thumbnails;
    shown.shaper = details.shaper;
    shown.instanceLayouts = details_->Layouts();
    auto made = args.extensions->MakeAssetDetails(shown);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    content_ = Move(made.Value());
    details_->Attach(content_);
    return Result<void>::Success();
}

Result<void> IkRigWindow::BuildMessages(const IkRigWindowArgs& args) noexcept {
    auto view = SharedPtr<MessageLogListView>::TryMake(allocator_, allocator_);
    if (!view) {
        return Result<void>::Failure(view.Error());
    }

    if (auto ready = view.Value()->Initialize(
            {.shaper = shaper_,
             .platform = {.writeClipboardText = args.platform.writeClipboardText},
             .hasFilter = false,
             .emptyText = Text(ik_rig_window::NoMessagesText)});
        !ready) {
        return ready;
    }

    messagesView_ = Move(view.Value());
    messagesView_->SetSource(&state_.Messages());
    return Result<void>::Success();
}

Result<void> IkRigWindow::BuildActions() noexcept {
    auto actions = SharedPtr<IkRigActions>::TryMake(allocator_, allocator_);
    if (!actions) {
        return Result<void>::Failure(actions.Error());
    }

    actions_ = Move(actions.Value());
    actions_->Start({.state = &state_,
                     .edits = edits_.Get(),
                     .resetPreview = Delegate<void()>::CreateLambda([this]() noexcept {
                         preview_->Solver().ReleaseGoals();
                         preview_->ShowReferencePose();
                     }),
                     .notify = IkRigActions::NoticeHandler::CreateRaw(this, &IkRigWindow::Notify)});
    return Result<void>::Success();
}

Result<void> IkRigWindow::BuildCommands(const IkRigWindowArgs& args) noexcept {
    auto commands = MakeIkRigCommandList(allocator_, args.commandSet, *args.editor->bindings,
                                         actions_, preview_);
    if (!commands) {
        return Result<void>::Failure(commands.Error());
    }

    commands_ = Move(commands.Value());
    ui::ToolBarBuilder builder(allocator_, shaper_, commands_, ui::ToolBarKind::Normal);
    builder.AddCommand(IkRigAssetSettingsCommand, ui::MenuCheckKind::None, ui::icons::Settings);
    auto end = builder.MakeToolBar();
    if (!end) {
        return Result<void>::Failure(end.Error());
    }

    toolBarEnd_ = SharedPtr<ui::Element>(Move(end.Value()));
    return Result<void>::Success();
}

Result<void> IkRigWindow::BuildAdding(const IkRigWindowArgs& args) noexcept {
    return add_.Start(
        {.state = &state_,
         .edits = edits_.Get(),
         .shaper = shaper_,
         .platform = args.platform,
         .findAnchor = Delegate<const ui::Element*()>::CreateLambda(
             [this]() noexcept { return static_cast<const ui::Element*>(docks_.Get()); }),
         .notify = IkRigActions::NoticeHandler::CreateRaw(this, &IkRigWindow::Notify)});
}

Result<void> IkRigWindow::BuildHierarchy(const IkRigWindowArgs& args) noexcept {
    auto source = SharedPtr<IkRigTreeSource>::TryMake(allocator_, allocator_);
    auto commands = SharedPtr<IkRigHierarchyCommands>::TryMake(allocator_, allocator_);
    auto panel = SharedPtr<IkRigHierarchyPanel>::TryMake(allocator_, allocator_);
    if (!source || !commands || !panel) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    treeSource_ = Move(source.Value());
    hierarchyCommands_ = Move(commands.Value());
    hierarchy_ = Move(panel.Value());
    Result<void> ready = treeSource_->Start(state_, ik_rig_window::CurrentTextContext());
    ready =
        ready
            ? hierarchyCommands_->Start({.state = &state_,
                                         .edits = edits_.Get(),
                                         .actions = actions_,
                                         .add = &add_,
                                         .set = args.commandSet,
                                         .bindings = args.editor->bindings,
                                         .shaper = shaper_,
                                         .beginRename = Delegate<void(Name, uint32)>::CreateLambda(
                                             [this](Name goal, uint32 user) noexcept {
                                                 hierarchy_->Tree()->BeginRename(goal, user);
                                             })})
            : Move(ready);
    return ready ? hierarchy_->Initialize({.tree = {.state = &state_,
                                                    .edits = edits_.Get(),
                                                    .source = treeSource_,
                                                    .commands = hierarchyCommands_,
                                                    .shaper = shaper_,
                                                    .platform = args.platform},
                                           .browsing = args.editor->details.browsing})
                 : Move(ready);
}

Result<void> IkRigWindow::BuildLists(const IkRigWindowArgs& args) noexcept {
    auto bones = SharedPtr<IkRigBoneSource>::TryMake(allocator_, allocator_);
    auto solvers = SharedPtr<IkRigSolverStack>::TryMake(allocator_, allocator_);
    auto chains = SharedPtr<IkRigChainPanel>::TryMake(allocator_, allocator_);
    if (!bones || !solvers || !chains) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    bones_ = Move(bones.Value());
    solvers_ = Move(solvers.Value());
    chains_ = Move(chains.Value());
    auto mirror = Delegate<void(Span<const Name>)>::CreateLambda(
        [this](Span<const Name> names) noexcept { add_.MirrorChains(names); });
    Result<void> ready =
        solvers_->Initialize({.state = &state_, .edits = edits_.Get(), .shaper = shaper_});
    return ready ? chains_->Initialize({.list = {.state = &state_,
                                                 .edits = edits_.Get(),
                                                 .bones = bones_,
                                                 .shaper = shaper_,
                                                 .platform = args.platform,
                                                 .onMirror = Move(mirror)},
                                        .onAdd = Delegate<void()>::CreateLambda(
                                            [this]() noexcept { add_.AddChains(); })})
                 : Move(ready);
}

Result<void> IkRigWindow::BuildDocks(const IkRigWindowArgs& args) noexcept {
    auto made = SharedPtr<ui::DockManager>::TryMake(allocator_, allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    ui::DockManager& area = *made.Value();
    area.SetTextShaper(shaper_);
    Result<void> ready = RegisterTabs(area);
    ready = ready ? PlaceTabs(area) : Move(ready);
    ready = ready ? BuildPreviewScene(args, area) : Move(ready);
    // 겹친 탭은 먼저 적은 것이 앞이다.
    ready = ready ? area.ActivateTab(IkRigDetailsTab) : Move(ready);
    if (ready) {
        docks_ = Move(made.Value());
        ConnectPreviewScene();
    }

    return ready;
}

Result<void> IkRigWindow::PlaceTabs(ui::DockManager& area) noexcept {
    using namespace ik_rig_window;
    Result<void> ready = area.OpenTab(IkRigViewportTab);
    ready =
        ready ? area.Dock(IkRigOutputLogTab, IkRigViewportTab, ui::DockSide::Bottom, OutputLogShare)
              : Move(ready);
    ready =
        ready ? area.DockAtEdge(IkRigDetailsTab, ui::DockSide::Right, DetailsShare) : Move(ready);
    ready = ready ? area.Dock(IkRigAssetBrowserTab, IkRigDetailsTab, ui::DockSide::Bottom,
                              AssetBrowserShare)
                  : Move(ready);
    ready = ready ? area.Dock(IkRigRetargetingTab, IkRigAssetBrowserTab, ui::DockSide::Center)
                  : Move(ready);
    ready = ready ? area.ActivateTab(IkRigAssetBrowserTab) : Move(ready);
    ready = ready ? area.DockAtEdge(IkRigHierarchyTab, ui::DockSide::Left, HierarchyShare)
                  : Move(ready);
    ready = ready ? area.Dock(IkRigSolverStackTab, IkRigHierarchyTab, ui::DockSide::Bottom,
                              SolverStackShare)
                  : Move(ready);
    return ready ? area.SetHideTabWell(IkRigViewportTab, true) : Move(ready);
}

Result<void> IkRigWindow::RegisterTabs(ui::DockManager& area) noexcept {
    using namespace ik_rig_window;
    struct Tab {
        StringView id;
        TextLiteral title;
        ui::VectorImageKey icon;
        SharedPtr<ui::Element> content;
        ModuleLease lease;
    };
    const Tab tabs[] = {
        {IkRigViewportTab, ViewportText, panel_icons::Viewport, preview_->Content(), {}},
        {IkRigAssetBrowserTab, AssetBrowserText, ui::icons::BrowseContent, animations_, {}},
        {IkRigHierarchyTab, HierarchyText, HierarchyIcon, SharedPtr<ui::Element>(hierarchy_), {}},
        {IkRigSolverStackTab,
         SolverStackText,
         SolverStackIcon,
         SharedPtr<ui::Element>(solvers_),
         {}},
        {IkRigRetargetingTab,
         RetargetingText,
         RetargetingIcon,
         SharedPtr<ui::Element>(chains_),
         {}},
        {IkRigDetailsTab, DetailsText, panel_icons::Details, content_.element, content_.lease},
        {IkRigOutputLogTab,
         OutputLogText,
         panel_icons::MessageLog,
         SharedPtr<ui::Element>(messagesView_),
         {}}};
    for (const Tab& tab : tabs) {
        auto spawner =
            ui::MakeDockTabSpawner(allocator_, shaper_, tab.title, tab.content, tab.lease);
        if (!spawner) {
            return Result<void>::Failure(spawner.Error());
        }

        auto ready = area.RegisterSpawner(tab.id, Text(tab.title), {}, ui::DockRole::Panel, true,
                                          true, Move(spawner.Value()));
        ready = ready ? area.SetTabIcon(tab.id, tab.icon) : Move(ready);
        if (!ready) {
            return ready;
        }
    }

    return Result<void>::Success();
}

void IkRigWindow::Release() noexcept {
    if (isReleased_) {
        return;
    }

    isReleased_ = true;
    watch_.Reset();
    if (actions_) {
        actions_->Release();
    }

    add_.Release();
    if (hierarchyCommands_) {
        hierarchyCommands_->Release();
    }

    if (hierarchy_) {
        hierarchy_->Release();
    }

    // 목록은 탭이 쥐므로 창보다 오래 남을 수 있다.
    if (messagesView_) {
        messagesView_->SetSource(nullptr);
    }

    if (solvers_) {
        solvers_->Release();
    }

    if (chains_) {
        chains_->Release();
    }

    // 대리 문서를 보이던 화면을 rig로 돌린 뒤 내용을 놓는다.
    if (details_) {
        details_->Release();
    }

    ReleasePreview();
    goalDrag_.Release();
    cells_.Clear();
    if (content_.release.IsBound()) {
        Delegate<void()> release = Move(content_.release);
        release.Execute();
    }

    state_.Release();
    edits_.Reset();
    assets_ = nullptr;
    window_ = nullptr;
}

IkRigHierarchyPanel* IkRigWindow::Hierarchy() const noexcept {
    return hierarchy_.Get();
}

IkRigSolverStack* IkRigWindow::SolverStack() const noexcept {
    return solvers_.Get();
}

IkRigChainPanel* IkRigWindow::Chains() const noexcept {
    return chains_.Get();
}

Result<void> IkRigWindow::FillToolBar(ui::ToolBarBuilder& bar) noexcept {
    using namespace ik_rig_window;
    if (isReleased_) {
        return Result<void>::Success();
    }

    StartWatching();
    bar.AddCommand(IkRigResetCommand, *commands_, ui::MenuCheckKind::None, ui::icons::Refresh);
    bar.AddSeparator();
    bar.AddCommand(IkRigAutoChainsCommand, *commands_, ui::MenuCheckKind::None, AutoChainsIcon);
    bar.AddCommand(IkRigAutoIkCommand, *commands_, ui::MenuCheckKind::None, AutoIkIcon);
    return Result<void>::Success();
}

void IkRigWindow::StartWatching() noexcept {
    ui::Application* const app = !watch_ && docks_ ? ui::Application::Find(*docks_) : nullptr;
    if (app == nullptr) {
        return;
    }

    auto timer = app->StartFrameTimer(
        docks_, Delegate<void(double)>::CreateLambda([this](double) noexcept { Update(); }));
    if (!timer) {
        Log::Warning(LogEditorAnimation, "The IK rig editor cannot follow its asset ({Error})",
                     ErrorCodeName(timer.Error()));
        return;
    }

    watch_ = Move(timer.Value());
}

void IkRigWindow::Update() noexcept {
    if (isReleased_) {
        return;
    }

    if (const TextContextSnapshot context = ik_rig_window::CurrentTextContext();
        context.Revision() != textRevision_) {
        textRevision_ = context.Revision();
        treeSource_->SetContext(context);
        if (auto shown = state_.Messages().SetContext(context); !shown) {
            Log::Warning(LogEditorAnimation,
                         "The IK rig messages keep their previous language ({Error})",
                         ErrorCodeName(shown.Error()));
        }
    }

    (void)state_.Update();
    bones_->Show(state_.Mesh());
    hierarchy_->Update();
    solvers_->Update();
    chains_->Update();
    UpdatePreview();
    details_->Update();
    messagesView_->Refresh();
}

void IkRigWindow::Notify(const IkRigNotice& notice) noexcept {
    if (window_ == nullptr) {
        return;
    }

    ui::NotificationInfo info(allocator_);
    info.text = notice.text.Clone();
    info.expireDuration = notice.seconds;
    info.defaultState = notice.isFailure ? ui::NotificationCompletionState::Fail
                                         : ui::NotificationCompletionState::Success;
    window_->Notify(Move(info), false);
}

void IkRigWindow::NotifyEditFailed(StringView title, ErrorCode error) noexcept {
    Log::Warning(LogEditorAnimation, "The IK rig edit {Edit} failed ({Error})", title,
                 ErrorCodeName(error));
    if (window_ == nullptr) {
        return;
    }

    ui::NotificationInfo info(allocator_);
    info.text = Text(ik_rig_window::EditFailedText);
    info.subText = ik_rig_window::ReasonText(error);
    info.expireDuration = ik_rig_window::FailureSeconds;
    info.defaultState = ui::NotificationCompletionState::Fail;
    window_->Notify(Move(info), false);
}

bool IkRigWindow::SelfCheck(const PanelSelfCheckContext&) noexcept {
    bool passed = true;
    ExpectSelfCheck(docks_->IsOpen(IkRigViewportTab) && docks_->IsOpen(IkRigOutputLogTab) &&
                        docks_->IsOpen(IkRigDetailsTab) && docks_->IsOpen(IkRigAssetBrowserTab) &&
                        docks_->IsOpen(IkRigHierarchyTab) && docks_->IsOpen(IkRigSolverStackTab) &&
                        docks_->IsOpen(IkRigRetargetingTab),
                    "IK rig editor",
                    "the Viewport, Output Log, Details, Asset Browser, Hierarchy, Solver "
                    "Stack and IK Retargeting tabs are open",
                    passed);
    return passed;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
