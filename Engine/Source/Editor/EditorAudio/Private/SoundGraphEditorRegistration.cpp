#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SoundGraphEditorRegistration.h"

#include "AudioAssetCreate.h"
#include "EditorAudioLog.h"
#include "SoundGraphEditorCreate.h"
#include "SoundGraphEditorVisuals.h"
#include "SoundPreviewPlayer.h"

#include <AssetCooker/EditorDependencyOpener.h>
#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/LogicalPath.h>
#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <EditorAudio/SoundGraphEditorIds.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/GraphEditing/GraphEditing.h>
#include <EditorFramework/Commands/GenericCommandIds.h>
#include <EditorFramework/Menus/MenuEntryDesc.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Menus/MenuSectionDesc.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <EditorFramework/Shell/AssetPreSaveExtension.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <GraphView/GraphEditorActions.h>
#include <GraphView/GraphEditorCommandIds.h>
#include <GraphView/GraphVisualRegistry.h>
#include <Localization/Loc.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Fatal.h>
#include <SoundGraph/SoundGraph.generated.h>
#include <SoundGraph/SoundGraph.h>
#include <SoundGraph/SoundGraphPatch.generated.h>
#include <SoundGraph/SoundGraphPatch.h>
#include <SoundGraphTools/SoundGraphNodeRegistry.h>
#include <SoundGraphTools/SoundGraphReferences.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Notifications/NotificationInfo.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral GraphEditorText = Loc("SoundGraphEditor.Name", "Sound Graph Editor");
constexpr TextLiteral PatchEditorText =
    Loc("SoundGraphEditor.PatchName", "Sound Graph Patch Editor");
// 기본 배치가 바뀌면 올린다. 저장한 옛 배치를 버린다.
constexpr uint32 LayoutVersion = 3;

constexpr TextLiteral CommandCategoryText =
    Loc("SoundGraphEditor.Commands.Category", "Sound Graph Editor");

struct CommandRow {
    Guid id;
    TextLiteral label;
    TextLiteral toolTip;
    ui::CommandChords chords{};
};

constexpr CommandRow CommandRows[] = {
    {SoundGraphEditorPlayCommand, Loc("SoundGraphEditor.Commands.Play", "Play"),
     Loc("SoundGraphEditor.Commands.PlayToolTip", "Plays (or restarts) the sound graph.")},
    {SoundGraphEditorStopCommand, Loc("SoundGraphEditor.Commands.Stop", "Stop"),
     Loc("SoundGraphEditor.Commands.StopToolTip", "Stops the sound graph if it is playing.")},
    {SoundGraphEditorTogglePlaybackCommand,
     Loc("SoundGraphEditor.Commands.TogglePlayback", "Toggle Playback"),
     Loc("SoundGraphEditor.Commands.TogglePlaybackToolTip", "Plays or stops the sound graph."),
     {.primary = {.key = input::Key::Space}, .secondary = {}}},
    {SoundGraphEditorHomeCommand, Loc("SoundGraphEditor.Commands.Home", "Home"),
     Loc("SoundGraphEditor.Commands.HomeToolTip", "Goes to the output node on the canvas.")},
    {SoundGraphEditorCurveWiresCommand, Loc("SoundGraphEditor.Commands.CurveWires", "Curve"),
     Loc("SoundGraphEditor.Commands.CurveWiresToolTip", "Draws wires as curves.")},
    {SoundGraphEditorLineWiresCommand, Loc("SoundGraphEditor.Commands.LineWires", "Line"),
     Loc("SoundGraphEditor.Commands.LineWiresToolTip",
         "Draws wires as straight lines with rounded corners.")},
    {SoundGraphEditorRefreshPatchNodesCommand,
     Loc("SoundGraphEditor.Commands.RefreshPatchNodes", "Refresh Patch Nodes"),
     Loc("SoundGraphEditor.Commands.RefreshPatchNodesToolTip",
         "Updates the pins of patch nodes to match their patches.")},
    {SoundGraphEditorAnimateWiresCommand,
     Loc("SoundGraphEditor.Commands.AnimateWires", "Animate Wires"),
     Loc("SoundGraphEditor.Commands.AnimateWiresToolTip",
         "Shows sound levels and values on the wires while the graph plays.")},
    {SoundGraphEditorShowMeterCommand, Loc("SoundGraphEditor.Commands.ShowMeter", "Meter"),
     Loc("SoundGraphEditor.Commands.ShowMeterToolTip",
         "Shows the level of each channel in the Analyzers tab.")},
    {SoundGraphEditorShowOscilloscopeCommand,
     Loc("SoundGraphEditor.Commands.ShowOscilloscope", "Oscilloscope"),
     Loc("SoundGraphEditor.Commands.ShowOscilloscopeToolTip",
         "Shows the waveform in the Analyzers tab.")},
    {SoundGraphEditorShowSpectrumCommand, Loc("SoundGraphEditor.Commands.ShowSpectrum", "Spectrum"),
     Loc("SoundGraphEditor.Commands.ShowSpectrumToolTip",
         "Shows the level of each frequency in the Analyzers tab.")},
    {SoundGraphEditorShowLoudnessCommand, Loc("SoundGraphEditor.Commands.ShowLoudness", "Loudness"),
     Loc("SoundGraphEditor.Commands.ShowLoudnessToolTip",
         "Shows the perceived loudness in the Analyzers tab.")},
    {SoundGraphEditorShowVectorscopeCommand,
     Loc("SoundGraphEditor.Commands.ShowVectorscope", "Vectorscope"),
     Loc("SoundGraphEditor.Commands.ShowVectorscopeToolTip",
         "Shows the left channel against the right channel in the Analyzers tab.")},
    {SoundGraphEditorShowSpectrogramCommand,
     Loc("SoundGraphEditor.Commands.ShowSpectrogram", "Spectrogram"),
     Loc("SoundGraphEditor.Commands.ShowSpectrogramToolTip",
         "Shows the level of each frequency over time in the Analyzers tab.")}};

constexpr ui::VectorImageKey RefreshPatchNodesIcon =
    ui::VectorImageKey::FromPath("SoundGraphEditor/RefreshPatchNodes");

constexpr ui::VectorImageKey AnalyzersIcon =
    ui::VectorImageKey::FromPath("SoundGraphEditor/Analyzers");
constexpr TextLiteral AnalyzersText = Loc("SoundGraphEditor.ToolBar.Analyzers", "Analyzers");
constexpr TextLiteral AnalyzersToolTipText =
    Loc("SoundGraphEditor.ToolBar.AnalyzersToolTip", "Choose what the Analyzers tab shows");

constexpr TextLiteral WiresText = Loc("SoundGraphEditor.ToolBar.Wires", "Wires");
constexpr TextLiteral WiresToolTipText =
    Loc("SoundGraphEditor.ToolBar.WiresToolTip", "Choose how wires are drawn");

constexpr TextLiteral StaleGraphsText =
    Loc("SoundGraphEditor.StaleGraphs", "Save these sound graphs again to use the changed patch");
constexpr TextLiteral StaleGraphsMoreText =
    Loc("SoundGraphEditor.StaleGraphsMore", "{Names} and {Count} more");
// 알림에 이름을 적는 그래프 수다.
constexpr usize StaleGraphNames = 5;

MenuEntryDesc CommandEntry(StringView name, Guid command, ui::VectorImageKey icon = {},
                           ui::MenuCheckKind check = ui::MenuCheckKind::None) noexcept {
    return MenuEntryDesc{.kind = MenuEntryKind::Command,
                         .name = name,
                         .action = {.check = check, .icon = icon},
                         .command = command};
}

Result<void> AddPlaybackSection(MenuRegistry& menus, const MenuOwnerToken& owner,
                                StringView toolBar) noexcept {
    if (auto added = menus.AddSection(owner, toolBar, {.name = SoundGraphEditorPlaybackSection});
        !added) {
        return added;
    }

    if (auto added =
            menus.AddEntry(owner, toolBar, SoundGraphEditorPlaybackSection,
                           CommandEntry("Play", SoundGraphEditorPlayCommand, ui::icons::Play));
        !added) {
        return added;
    }

    return menus.AddEntry(owner, toolBar, SoundGraphEditorPlaybackSection,
                          CommandEntry("Stop", SoundGraphEditorStopCommand, ui::icons::Stop));
}

// Home과 그래프 묶음이다(두 툴바가 같다).
Result<void> AddGraphSections(MenuRegistry& menus, const MenuOwnerToken& owner,
                              StringView toolBar) noexcept {
    if (auto added = menus.AddSection(owner, toolBar, {.name = SoundGraphEditorToolsSection});
        !added) {
        return added;
    }

    if (auto added = menus.AddSection(owner, toolBar, {.name = SoundGraphEditorGraphSection});
        !added) {
        return added;
    }

    if (auto added =
            menus.AddEntry(owner, toolBar, SoundGraphEditorToolsSection,
                           CommandEntry("Home", SoundGraphEditorHomeCommand, GraphHomeIcon));
        !added) {
        return added;
    }

    if (auto added = menus.AddEntry(
            owner, toolBar, SoundGraphEditorGraphSection,
            CommandEntry("AutoArrange", GraphAutoArrangeCommand, GraphAutoArrangeIcon));
        !added) {
        return added;
    }

    if (auto added = menus.AddEntry(owner, toolBar, SoundGraphEditorGraphSection,
                                    CommandEntry("RefreshPatchNodes",
                                                 SoundGraphEditorRefreshPatchNodesCommand,
                                                 RefreshPatchNodesIcon));
        !added) {
        return added;
    }

    return menus.AddEntry(
        owner, toolBar, SoundGraphEditorGraphSection,
        {.kind = MenuEntryKind::SubMenu,
         .name = "Wires",
         .label = Text(WiresText),
         .action = {.icon = GraphWireStyleIcon, .toolTip = Text(WiresToolTipText)},
         .subMenu = SoundGraphEditorWiresMenuName});
}

Result<void> AddWiresMenu(MenuRegistry& menus, const MenuOwnerToken& owner) noexcept {
    if (auto added = menus.RegisterMenu(owner, SoundGraphEditorWiresMenuName); !added) {
        return added;
    }

    if (auto added =
            menus.AddEntry(owner, SoundGraphEditorWiresMenuName, SoundGraphEditorWireShapeSection,
                           CommandEntry("CurveWires", SoundGraphEditorCurveWiresCommand, {},
                                        ui::MenuCheckKind::Radio));
        !added) {
        return added;
    }

    if (auto added =
            menus.AddEntry(owner, SoundGraphEditorWiresMenuName, SoundGraphEditorWireShapeSection,
                           CommandEntry("LineWires", SoundGraphEditorLineWiresCommand, {},
                                        ui::MenuCheckKind::Radio));
        !added) {
        return added;
    }

    return menus.AddEntry(owner, SoundGraphEditorWiresMenuName, SoundGraphEditorWireActivitySection,
                          CommandEntry("AnimateWires", SoundGraphEditorAnimateWiresCommand, {},
                                       ui::MenuCheckKind::Check));
}

Result<void> AddAnalyzersMenu(MenuRegistry& menus, const MenuOwnerToken& owner) noexcept {
    if (auto added = menus.AddSection(owner, SoundGraphEditorToolBarName,
                                      {.name = SoundGraphEditorAnalyzersSection});
        !added) {
        return added;
    }

    if (auto added = menus.AddEntry(
            owner, SoundGraphEditorToolBarName, SoundGraphEditorAnalyzersSection,
            {.kind = MenuEntryKind::SubMenu,
             .name = "Analyzers",
             .label = Text(AnalyzersText),
             .action = {.icon = AnalyzersIcon, .toolTip = Text(AnalyzersToolTipText)},
             .subMenu = SoundGraphEditorAnalyzersMenuName});
        !added) {
        return added;
    }

    if (auto added = menus.RegisterMenu(owner, SoundGraphEditorAnalyzersMenuName); !added) {
        return added;
    }

    struct Row {
        StringView name;
        Guid command;
    };

    constexpr Row Rows[] = {{"Meter", SoundGraphEditorShowMeterCommand},
                            {"Loudness", SoundGraphEditorShowLoudnessCommand},
                            {"Oscilloscope", SoundGraphEditorShowOscilloscopeCommand},
                            {"Vectorscope", SoundGraphEditorShowVectorscopeCommand},
                            {"Spectrum", SoundGraphEditorShowSpectrumCommand},
                            {"Spectrogram", SoundGraphEditorShowSpectrogramCommand}};
    for (const Row& row : Rows) {
        if (auto added = menus.AddEntry(
                owner, SoundGraphEditorAnalyzersMenuName, SoundGraphEditorAnalyzersSection,
                CommandEntry(row.name, row.command, {}, ui::MenuCheckKind::Check));
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace

void SoundGraphNodesDeleter::operator()(soundgraph::SoundGraphNodeRegistry* nodes) const noexcept {
    DestroyAt(nodes);
    if (!allocator->Deallocate(nodes)) {
        platform::Fatal("The sound graph node registry storage could not be released");
    }
}

SoundGraphEditorRegistration::SoundGraphEditorRegistration(Allocator& allocator) noexcept
    : allocator_(allocator), windows_(allocator) {
}

SoundGraphEditorRegistration::~SoundGraphEditorRegistration() noexcept {
    Release();
}

Result<void> SoundGraphEditorRegistration::Register(const Shell& shell,
                                                    const ModuleLease& lease) noexcept {
    if (extensions_ != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    extensions_ = &shell.extensions;
    kinds_ = &shell.kinds;
    commands_ = &shell.commands;
    notifications_ = &shell.notifications;
    player_ = &shell.player;
    preferences_.Attach(shell.extensions);
    Result<void> registered = RegisterCommands(shell, lease);
    if (registered) {
        registered = RegisterToolBars(shell.menus, lease);
    }

    if (registered) {
        registered = RegisterEditor(SoundGraphEditorKind::Graph, lease, graphEditor_);
    }

    if (registered) {
        registered = RegisterEditor(SoundGraphEditorKind::Patch, lease, patchEditor_);
    }

    if (registered) {
        registered = RegisterPreSaves(lease);
    }

    if (!registered) {
        Log::Error(LogEditorAudio, "The sound graph editor could not be registered ({Error})",
                   ErrorCodeName(registered.Error()));
        Release();
    }

    return registered;
}

void SoundGraphEditorRegistration::Release() noexcept {
    // 편집기를 놓으면 host가 그 창의 내용을 놓는다. 내용이 노드 등록부와 재생기를 쓰므로 먼저다.
    graphEditor_.Reset();
    patchEditor_.Reset();
    graphPreSave_.Reset();
    patchPreSave_.Reset();
    menuOwner_.Reset();
    commandsToken_.Reset();
    if (commandSet_) {
        // 부모 셋은 GraphView 모듈의 것이다.
        (void)commandSet_->SetParent(nullptr);
    }

    ReleaseNodes();
    extensions_ = nullptr;
    kinds_ = nullptr;
    commands_ = nullptr;
    notifications_ = nullptr;
    player_ = nullptr;
    preferences_.Detach();
}

void SoundGraphEditorRegistration::ReleaseNodes() noexcept {
    // 창을 닫아도 그래프 세션은 남아 등록부를 가리킨다. 셸이 끝났으면 세션도 이미 없다.
    GraphEditing* graphs = extensions_ != nullptr ? extensions_->Graphs() : nullptr;
    if (nodes_ && graphs != nullptr) {
        if (auto closed = graphs->CloseSessions(nodes_->Registry()); !closed) {
            Log::Error(LogEditorAudio,
                       "The sound graph sessions could not be closed ({Error}); the node registry "
                       "is kept",
                       ErrorCodeName(closed.Error()));
            // 의도한 누수다. 세션이 가리키는 등록부를 부수지 않는다.
            (void)nodes_.Release();
        }
    }

    nodes_.Reset();
    visuals_.Reset();
}

Result<void> SoundGraphEditorRegistration::RegisterCommands(const Shell& shell,
                                                            const ModuleLease& lease) noexcept {
    if (!commandSet_) {
        auto made = SharedPtr<ui::CommandSet>::TryMake(allocator_, allocator_);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        for (const CommandRow& row : CommandRows) {
            if (auto added = made.Value()->Add(row.id, Text(row.label), Text(row.toolTip),
                                               row.chords, Text(CommandCategoryText));
                !added) {
                return added;
            }
        }

        commandSet_ = Move(made.Value());
    }

    // 부모는 단축키가 겹치는지 보는 범위다. 없으면 창도 열리지 않는다(Build의 NotReady).
    const ui::CommandSet* parent = shell.commands.FindSet(GraphEditorCommandSetName);
    if (parent == nullptr) {
        Log::Warning(LogEditorAudio, "The sound graph editor commands have no graph editor command "
                                     "set to check shortcut clashes against");
    }

    if (auto parented = commandSet_->SetParent(parent); !parented) {
        return parented;
    }

    auto token = shell.commands.RegisterSet(SoundGraphEditorCommandSetName, *commandSet_, lease);
    if (!token) {
        return Result<void>::Failure(token.Error());
    }

    commandsToken_ = Move(token.Value());
    return Result<void>::Success();
}

Result<void> SoundGraphEditorRegistration::RegisterToolBars(MenuRegistry& menus,
                                                            const ModuleLease& lease) noexcept {
    auto owner = menus.CreateOwner("EditorAudio.SoundGraphEditor", lease);
    if (!owner) {
        return Result<void>::Failure(owner.Error());
    }

    menuOwner_ = Move(owner.Value());
    if (auto added = AddPlaybackSection(menus, menuOwner_, SoundGraphEditorToolBarName); !added) {
        return added;
    }

    for (const StringView toolBar :
         {SoundGraphEditorToolBarName, SoundGraphPatchEditorToolBarName}) {
        if (auto added = AddGraphSections(menus, menuOwner_, toolBar); !added) {
            return added;
        }
    }

    if (auto added = AddWiresMenu(menus, menuOwner_); !added) {
        return added;
    }

    return AddAnalyzersMenu(menus, menuOwner_);
}

Result<void> SoundGraphEditorRegistration::RegisterEditor(SoundGraphEditorKind kind,
                                                          const ModuleLease& lease,
                                                          ShellExtensionToken& out) noexcept {
    const bool patch = kind == SoundGraphEditorKind::Patch;
    SoundGraphEditorRegistration* self = this;
    auto editor = extensions_->RegisterAssetEditor(
        patch ? ObjectTypeIdOf<SoundGraphPatch>() : ObjectTypeIdOf<SoundGraph>(),
        {.name = patch ? SoundGraphPatchEditorName : SoundGraphEditorName,
         .displayName = Text(patch ? PatchEditorText : GraphEditorText),
         .make = AssetEditorFactory::CreateLambda(
             [self, kind](const AssetEditorArgs& args) noexcept { return self->Make(kind, args); }),
         .layoutVersion = LayoutVersion,
         .selfCheck = AssetEditorSelfCheck::CreateLambda(
             [self](ui::Element& content, const PanelSelfCheckContext& context) noexcept {
                 return self->SelfCheck(content, context);
             }),
         .lease = lease});
    if (!editor) {
        return Result<void>::Failure(editor.Error());
    }

    out = Move(editor.Value());
    return Result<void>::Success();
}

Result<void> SoundGraphEditorRegistration::RegisterPreSaves(const ModuleLease& lease) noexcept {
    auto graph = extensions_->RegisterAssetPreSave(
        {.type = ObjectTypeIdOf<SoundGraph>(),
         .hook = AssetPreSaveHook::CreateLambda(
             [](const AssetPreSaveArgs& args) noexcept { return SyncReferences(args); }),
         .lease = lease});
    if (!graph) {
        return Result<void>::Failure(graph.Error());
    }

    graphPreSave_ = Move(graph.Value());
    SoundGraphEditorRegistration* self = this;
    auto patch = extensions_->RegisterAssetPreSave(
        {.type = ObjectTypeIdOf<SoundGraphPatch>(),
         .hook = AssetPreSaveHook::CreateLambda([self](const AssetPreSaveArgs& args) noexcept {
             self->NoticeStaleGraphs(args);
             return Result<void>::Success();
         }),
         .lease = lease});
    if (!patch) {
        return Result<void>::Failure(patch.Error());
    }

    patchPreSave_ = Move(patch.Value());
    return Result<void>::Success();
}

Result<void> SoundGraphEditorRegistration::SyncReferences(const AssetPreSaveArgs& args) noexcept {
    uint64 opens = 0;
    EditorDependencyOpener opener(args.packages, opens);
    AssetDiagnostic failure;
    bool changed = false;
    auto synced = soundgraph::SyncSoundGraphReferences({.registry = &args.packages.Registry(),
                                                        .access = args.packages.Access(),
                                                        .opener = &opener,
                                                        .index = args.packages.Index(),
                                                        .failure = &failure},
                                                       args.object, changed);
    if (!synced) {
        Log::Error(LogEditorAudio,
                   "The references of the sound graph {Asset} could not be updated: {Reference} "
                   "failed ({Error}, {Diagnostic})",
                   args.asset, failure.asset, ErrorCodeName(synced.Error()),
                   AssetDiagnosticName(failure.code));
    }

    return synced;
}

void SoundGraphEditorRegistration::NoticeStaleGraphs(const AssetPreSaveArgs& args) noexcept {
    // 끊긴 참조 때문에 거부될 저장이면 알리지 않는다. 사용자가 답한 뒤의 저장이 다시 부른다.
    const EditorPackageInfo* package = args.packages.Find(args.asset);
    if (package != nullptr &&
        args.packages.FirstUnresolved(*package, args.approvedDrops) != nullptr) {
        return;
    }

    uint64 opens = 0;
    EditorDependencyOpener opener(args.packages, opens);
    Array<AssetId> stale(allocator_);
    if (auto found = soundgraph::FindSoundGraphsMissingPatchReferences(
            {.registry = &args.packages.Registry(),
             .access = args.packages.Access(),
             .opener = &opener,
             .index = args.packages.Index()},
            args.object, args.asset, stale);
        !found) {
        Log::Warning(LogEditorAudio,
                     "The sound graphs that use the patch {Asset} could not be checked ({Error})",
                     args.asset, ErrorCodeName(found.Error()));
        return;
    }

    if (stale.IsEmpty() || notifications_ == nullptr) {
        return;
    }

    String names(allocator_);
    usize named = 0;
    usize hidden = 0;
    const AssetIndex& index = *args.packages.Index();
    for (const AssetId id : stale) {
        // 찾기가 색인에서 준 id다.
        auto entry = index.FindById(id);
        if (!entry) {
            continue;
        }

        const StringView path = entry.Value()->path.View();
        Log::Warning(LogEditorAudio,
                     "The sound graph {Graph} must be saved again to use the patch {Patch}", path,
                     args.asset);
        if (named == StaleGraphNames) {
            ++hidden;
            continue;
        }

        auto parsed = ParseLogicalPath(allocator_, path);
        if ((named > 0 && !names.TryAppend(", ")) ||
            !names.TryAppend(parsed ? parsed.Value().Name() : path)) {
            return;
        }

        ++named;
    }

    if (named == 0) {
        return;
    }

    ui::NotificationInfo info(allocator_);
    info.text = Text(StaleGraphsText);
    info.subText =
        hidden == 0 ? Text::FromValue(names.View())
                    : Text::Format(StaleGraphsMoreText, {{"Names", Text::FromValue(names.View())},
                                                         {"Count", static_cast<uint64>(hidden)}});
    (void)notifications_->Add(Move(info));
}

Result<AssetEditorContent>
SoundGraphEditorRegistration::Make(SoundGraphEditorKind kind,
                                   const AssetEditorArgs& args) noexcept {
    using Made = Result<AssetEditorContent>;
    if (args.details.assets == nullptr) {
        return Made::Failure(ErrorCode::InvalidArgument);
    }

    if (auto ready = EnsureNodes(args.details.assets->Packages().Registry().Names()); !ready) {
        return Made::Failure(ready.Error());
    }

    auto window = SharedPtr<SoundGraphEditorWindow>::TryMake(allocator_, allocator_);
    if (!window) {
        return Made::Failure(window.Error());
    }

    if (auto built =
            window.Value()->Build({.editor = &args,
                                   .kind = kind,
                                   .commandSet = commandSet_,
                                   .extensions = extensions_,
                                   .nodes = nodes_.Get(),
                                   .visuals = visuals_,
                                   .player = player_,
                                   .preferences = &preferences_,
                                   .kinds = kinds_,
                                   .notifications = notifications_,
                                   .generic = commands_->FindSet(GenericCommandSetName),
                                   .graphEditor = commands_->FindSet(GraphEditorCommandSetName)});
        !built) {
        return Made::Failure(built.Error());
    }

    // 여기부터 실패하면 창이 부서지며 내용을 놓는다.
    if (auto kept = KeepWindow(window.Value()); !kept) {
        return Made::Failure(kept.Error());
    }

    auto release = Delegate<void()>::TryCreateLambda(
        allocator_, [kept = window.Value()]() noexcept { kept->Release(); });
    if (!release) {
        return Made::Failure(release.Error());
    }

    // 에셋 목록에서 듣던 소리는 편집기를 열면 처음부터 다시 들린다(UE와 같다).
    const AssetId asset = window.Value()->Asset();
    if (kind == SoundGraphEditorKind::Graph && player_->IsPlaying(asset)) {
        player_->Play(asset);
    }

    const SharedPtr<ui::DockManager>& docks = window.Value()->Docks();
    return Made::Success({.element = SharedPtr<ui::Element>(docks),
                          .commands = window.Value()->Commands(),
                          .elementCommands = window.Value()->ElementCommands(),
                          .docks = docks,
                          .release = Move(release.Value())});
}

Result<void>
SoundGraphEditorRegistration::KeepWindow(const SharedPtr<SoundGraphEditorWindow>& window) noexcept {
    for (usize at = windows_.Size(); at > 0; --at) {
        if (!windows_[at - 1].Lock()) {
            (void)windows_.TryRemoveAt(at - 1);
        }
    }

    return windows_.TryPushBack(WeakPtr<SoundGraphEditorWindow>(window));
}

void SoundGraphEditorRegistration::Tick() noexcept {
    for (usize at = 0; at < windows_.Size(); ++at) {
        if (const SharedPtr<SoundGraphEditorWindow> window = windows_[at].Lock()) {
            window->Update();
        }
    }
}

bool SoundGraphEditorRegistration::NeedsFrames() const noexcept {
    for (const WeakPtr<SoundGraphEditorWindow>& weak : windows_) {
        const SharedPtr<SoundGraphEditorWindow> window = weak.Lock();
        if (window && window->NeedsFrames()) {
            return true;
        }
    }

    return false;
}

SharedPtr<SoundGraphEditorWindow>
SoundGraphEditorRegistration::WindowOf(const ui::Element& content) const noexcept {
    for (const WeakPtr<SoundGraphEditorWindow>& weak : windows_) {
        SharedPtr<SoundGraphEditorWindow> window = weak.Lock();
        if (window && window->Docks().Get() == &content) {
            return window;
        }
    }

    return {};
}

bool SoundGraphEditorRegistration::SelfCheck(ui::Element& content,
                                             const PanelSelfCheckContext& context) noexcept {
    if (const SharedPtr<SoundGraphEditorWindow> window = WindowOf(content)) {
        return window->SelfCheck(context);
    }

    Log::Error(LogEditorAudio, "The sound graph editor self check got content it did not make");
    return false;
}

Result<void> SoundGraphEditorRegistration::EnsureNodes(NamePool* names) noexcept {
    if (nodes_) {
        return Result<void>::Success();
    }

    if (names == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto storage = allocator_.Allocate(sizeof(soundgraph::SoundGraphNodeRegistry),
                                       alignof(soundgraph::SoundGraphNodeRegistry));
    if (!storage) {
        return Result<void>::Failure(storage.Error());
    }

    UniquePtr<soundgraph::SoundGraphNodeRegistry, SoundGraphNodesDeleter> made(
        InitializeAt<soundgraph::SoundGraphNodeRegistry>(storage.Value(), allocator_, *names),
        SoundGraphNodesDeleter{&allocator_});
    if (auto ready = made->Initialize(); !ready) {
        Log::Error(LogEditorAudio, "The sound graph node registry could not be built ({Error})",
                   ErrorCodeName(ready.Error()));
        return ready;
    }

    auto visuals = MakeSoundGraphEditorVisuals(allocator_, *made);
    if (!visuals) {
        return Result<void>::Failure(visuals.Error());
    }

    visuals_ = Move(visuals.Value());
    nodes_ = Move(made);
    return Result<void>::Success();
}

Result<AssetId> SoundGraphEditorRegistration::Create(const AssetCreateArgs& args) noexcept {
    if (extensions_ == nullptr) {
        return Result<AssetId>::Failure(ErrorCode::NotReady);
    }

    const TypeId type = args.type;
    return CreateAudioAsset(allocator_, *extensions_, *notifications_, args,
                            AssetCreateInitializer::CreateLambda(
                                [this, type](const AssetCreateInitArgs& init) noexcept {
                                    // 노드 등록부는 첫 창이나 첫 만들기 때 만든다.
                                    const Result<void> ready =
                                        EnsureNodes(init.packages.Registry().Names());
                                    if (!ready) {
                                        return Result<void>::Failure(ready.Error());
                                    }

                                    return FillNewSoundGraph(nodes_->Registry(), type, init);
                                }));
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
