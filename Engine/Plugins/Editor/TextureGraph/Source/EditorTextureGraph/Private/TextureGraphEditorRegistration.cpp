#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TextureGraphEditorRegistration.h"

#include "EditorTextureGraphLog.h"
#include "TextureGraphAsset.h"
#include "TextureGraphEditorVisuals.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/AssetOperationReport.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/GraphEditing/GraphEditing.h>
#include <EditorFramework/Commands/GenericCommandIds.h>
#include <EditorFramework/Menus/MenuEntryDesc.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Menus/MenuSectionDesc.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EditorTextureGraph/TextureGraphEditorIds.h>
#include <GraphView/GraphEditorActions.h>
#include <GraphView/GraphEditorCommandIds.h>
#include <GraphView/GraphVisualRegistry.h>
#include <Localization/Loc.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Fatal.h>
#include <Platform/Thread.h>
#include <TextureGraph/TextureGraph.generated.h>
#include <TextureGraph/TextureGraph.h>
#include <TextureGraphTools/TextureGraphNodeRegistry.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/ThemeColors.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Notifications/NotificationInfo.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral KindText = Loc("TextureGraph.AssetKind", "Texture Graph");
constexpr TextLiteral CreateSectionText = Loc("TextureGraph.CreateSection", "Texture Graph");
constexpr TextLiteral EditorText = Loc("TextureGraph.Editor.Name", "Texture Graph Editor");
constexpr TextLiteral CreateFailedText =
    Loc("TextureGraph.Editor.CreateFailed", "{Name} could not be created");
constexpr TextLiteral WiresText = Loc("TextureGraph.Editor.ToolBar.Wires", "Wires");
constexpr TextLiteral WiresToolTipText =
    Loc("TextureGraph.Editor.ToolBar.WiresToolTip", "Choose how wires are drawn");

constexpr TextLiteral ChannelsText = Loc("TextureGraph.Editor.ToolBar.Channels", "Channels");
constexpr TextLiteral ChannelsToolTipText =
    Loc("TextureGraph.Editor.ToolBar.ChannelsToolTip", "Choose the channel that the preview shows");

constexpr ui::VectorImageKey KindIcon = ui::VectorImageKey::FromPath("AssetBrowser/TextureGraph");
constexpr ui::VectorImageKey ExportIcon =
    ui::VectorImageKey::FromPath("TextureGraphEditor/ExportTextures");
constexpr ui::VectorImageKey TileIcon =
    ui::VectorImageKey::FromPath("TextureGraphEditor/TilePreview");

constexpr ui::VectorImageKey AutoUpdateIcon =
    ui::VectorImageKey::FromPath("TextureGraphEditor/AutoUpdate");
constexpr ui::VectorImageKey ChannelsIcon =
    ui::VectorImageKey::FromPath("TextureGraphEditor/Channels");

// 기본 배치가 바뀌면 올린다. 저장한 옛 배치를 버린다.
constexpr uint32 LayoutVersion = 3;
// 그림 계산에 쓰는 worker의 상한이다. 부른 스레드도 계산하므로 코어 하나는 남긴다.
constexpr uint32 MaxPreviewWorkers = 7;

constexpr TextLiteral CommandCategoryText =
    Loc("TextureGraph.Editor.Commands.Category", "Texture Graph Editor");

struct CommandRow {
    Guid id;
    TextLiteral label;
    TextLiteral toolTip;
};

constexpr CommandRow CommandRows[] = {
    {TextureGraphEditorExportCommand, Loc("TextureGraph.Editor.Commands.Export", "Export Textures"),
     Loc("TextureGraph.Editor.Commands.ExportToolTip",
         "Chooses the outputs to create or update as texture assets.")},
    {TextureGraphEditorTilePreviewCommand,
     Loc("TextureGraph.Editor.Commands.TilePreview", "Tile Preview"),
     Loc("TextureGraph.Editor.Commands.TilePreviewToolTip",
         "Repeats the preview two times in each direction to show its seams.")},
    {TextureGraphEditorAutoUpdateCommand,
     Loc("TextureGraph.Editor.Commands.AutoUpdate", "Auto Update"),
     Loc("TextureGraph.Editor.Commands.AutoUpdateToolTip",
         "Computes the previews again after every change of the graph.")},
    {TextureGraphEditorUpdateCommand, Loc("TextureGraph.Editor.Commands.Update", "Update"),
     Loc("TextureGraph.Editor.Commands.UpdateToolTip", "Computes the previews again now.")},
    {TextureGraphEditorColorChannelCommand,
     Loc("TextureGraph.Editor.Commands.ColorChannel", "Color"),
     Loc("TextureGraph.Editor.Commands.ColorChannelToolTip", "Shows the color of the preview.")},
    {TextureGraphEditorRedChannelCommand, Loc("TextureGraph.Editor.Commands.RedChannel", "Red"),
     Loc("TextureGraph.Editor.Commands.RedChannelToolTip",
         "Shows only the red channel of the preview.")},
    {TextureGraphEditorGreenChannelCommand,
     Loc("TextureGraph.Editor.Commands.GreenChannel", "Green"),
     Loc("TextureGraph.Editor.Commands.GreenChannelToolTip",
         "Shows only the green channel of the preview.")},
    {TextureGraphEditorBlueChannelCommand, Loc("TextureGraph.Editor.Commands.BlueChannel", "Blue"),
     Loc("TextureGraph.Editor.Commands.BlueChannelToolTip",
         "Shows only the blue channel of the preview.")},
    {TextureGraphEditorAlphaChannelCommand,
     Loc("TextureGraph.Editor.Commands.AlphaChannel", "Alpha"),
     Loc("TextureGraph.Editor.Commands.AlphaChannelToolTip",
         "Shows only the alpha channel of the preview.")},
    {TextureGraphEditorHomeCommand, Loc("TextureGraph.Editor.Commands.Home", "Home"),
     Loc("TextureGraph.Editor.Commands.HomeToolTip", "Goes to the output node on the canvas.")},
    {TextureGraphEditorCurveWiresCommand, Loc("TextureGraph.Editor.Commands.CurveWires", "Curve"),
     Loc("TextureGraph.Editor.Commands.CurveWiresToolTip", "Draws wires as curves.")},
    {TextureGraphEditorLineWiresCommand, Loc("TextureGraph.Editor.Commands.LineWires", "Line"),
     Loc("TextureGraph.Editor.Commands.LineWiresToolTip",
         "Draws wires as straight lines with rounded corners.")}};

MenuEntryDesc CommandEntry(StringView name, Guid command, ui::VectorImageKey icon,
                           ui::MenuCheckKind check = ui::MenuCheckKind::None) noexcept {
    return MenuEntryDesc{.kind = MenuEntryKind::Command,
                         .name = name,
                         .action = {.check = check, .icon = icon},
                         .command = command};
}

Result<void> AddToolBarEntries(MenuRegistry& menus, const MenuOwnerToken& owner) noexcept {
    const StringView toolBar = TextureGraphEditorToolBarName;
    if (auto added = menus.AddEntry(
            owner, toolBar, TextureGraphEditorExportSection,
            CommandEntry("ExportTextures", TextureGraphEditorExportCommand, ExportIcon));
        !added) {
        return added;
    }

    if (auto added =
            menus.AddEntry(owner, toolBar, TextureGraphEditorPreviewSection,
                           CommandEntry("TilePreview", TextureGraphEditorTilePreviewCommand,
                                        TileIcon, ui::MenuCheckKind::Check));
        !added) {
        return added;
    }

    if (auto added =
            menus.AddEntry(owner, toolBar, TextureGraphEditorPreviewSection,
                           {.kind = MenuEntryKind::SubMenu,
                            .name = "Channels",
                            .label = Text(ChannelsText),
                            .action = {.icon = ChannelsIcon, .toolTip = Text(ChannelsToolTipText)},
                            .subMenu = TextureGraphEditorChannelsMenuName});
        !added) {
        return added;
    }

    if (auto added = menus.AddEntry(owner, toolBar, TextureGraphEditorPreviewSection,
                                    CommandEntry("AutoUpdate", TextureGraphEditorAutoUpdateCommand,
                                                 AutoUpdateIcon, ui::MenuCheckKind::Check));
        !added) {
        return added;
    }

    if (auto added = menus.AddEntry(
            owner, toolBar, TextureGraphEditorPreviewSection,
            CommandEntry("Update", TextureGraphEditorUpdateCommand, ui::icons::Refresh));
        !added) {
        return added;
    }

    if (auto added =
            menus.AddEntry(owner, toolBar, TextureGraphEditorGraphSection,
                           CommandEntry("Home", TextureGraphEditorHomeCommand, GraphHomeIcon));
        !added) {
        return added;
    }

    if (auto added = menus.AddEntry(
            owner, toolBar, TextureGraphEditorGraphSection,
            CommandEntry("AutoArrange", GraphAutoArrangeCommand, GraphAutoArrangeIcon));
        !added) {
        return added;
    }

    return menus.AddEntry(
        owner, toolBar, TextureGraphEditorGraphSection,
        {.kind = MenuEntryKind::SubMenu,
         .name = "Wires",
         .label = Text(WiresText),
         .action = {.icon = GraphWireStyleIcon, .toolTip = Text(WiresToolTipText)},
         .subMenu = TextureGraphEditorWiresMenuName});
}

Result<void> AddChannelEntries(MenuRegistry& menus, const MenuOwnerToken& owner) noexcept {
    if (auto added = menus.RegisterMenu(owner, TextureGraphEditorChannelsMenuName); !added) {
        return added;
    }

    struct Entry {
        StringView name;
        Guid command;
    };

    constexpr Entry Entries[] = {{"Color", TextureGraphEditorColorChannelCommand},
                                 {"Red", TextureGraphEditorRedChannelCommand},
                                 {"Green", TextureGraphEditorGreenChannelCommand},
                                 {"Blue", TextureGraphEditorBlueChannelCommand},
                                 {"Alpha", TextureGraphEditorAlphaChannelCommand}};
    for (const Entry& entry : Entries) {
        if (auto added = menus.AddEntry(
                owner, TextureGraphEditorChannelsMenuName, TextureGraphEditorChannelSection,
                CommandEntry(entry.name, entry.command, {}, ui::MenuCheckKind::Radio));
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> AddWireEntries(MenuRegistry& menus, const MenuOwnerToken& owner) noexcept {
    if (auto added = menus.RegisterMenu(owner, TextureGraphEditorWiresMenuName); !added) {
        return added;
    }

    if (auto added = menus.AddEntry(owner, TextureGraphEditorWiresMenuName,
                                    TextureGraphEditorWireShapeSection,
                                    CommandEntry("CurveWires", TextureGraphEditorCurveWiresCommand,
                                                 {}, ui::MenuCheckKind::Radio));
        !added) {
        return added;
    }

    return menus.AddEntry(owner, TextureGraphEditorWiresMenuName,
                          TextureGraphEditorWireShapeSection,
                          CommandEntry("LineWires", TextureGraphEditorLineWiresCommand, {},
                                       ui::MenuCheckKind::Radio));
}

} // namespace

void TextureGraphNodesDeleter::operator()(
    texturegraph::TextureGraphNodeRegistry* nodes) const noexcept {
    DestroyAt(nodes);
    if (!allocator->Deallocate(nodes)) {
        platform::Fatal("The texture graph node registry storage could not be released");
    }
}

TextureGraphEditorRegistration::TextureGraphEditorRegistration(Allocator& allocator) noexcept
    : allocator_(allocator), workers_(allocator), windows_(allocator) {
}

TextureGraphEditorRegistration::~TextureGraphEditorRegistration() noexcept {
    Release();
}

Result<void> TextureGraphEditorRegistration::Register(const Shell& shell,
                                                      const ModuleLease& lease) noexcept {
    if (extensions_ != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    extensions_ = &shell.extensions;
    kinds_ = &shell.kinds;
    commands_ = &shell.commands;
    notifications_ = &shell.notifications;
    materials_ = shell.materials;
    Result<void> registered = RegisterKind(lease);
    if (registered) {
        registered = RegisterCommands(lease);
    }

    if (registered) {
        registered = RegisterToolBar(shell.menus, lease);
    }

    if (registered) {
        registered = RegisterEditor(lease);
    }

    if (registered) {
        registered = RegisterFrame(lease);
    }

    if (!registered) {
        Log::Error(LogEditorTextureGraph,
                   "The texture graph editor could not be registered ({Error})",
                   ErrorCodeName(registered.Error()));
        Release();
    }

    return registered;
}

void TextureGraphEditorRegistration::Release() noexcept {
    // 편집기를 놓으면 host가 그 창의 내용을 놓는다. 내용이 노드 등록부와 worker를 쓰므로 먼저다.
    editor_.Reset();
    frame_.Reset();
    kind_.Reset();
    menuOwner_.Reset();
    commandsToken_.Reset();
    if (commandSet_) {
        // 부모 셋은 GraphView 모듈의 것이다.
        (void)commandSet_->SetParent(nullptr);
    }

    ReleaseNodes();
    if (workersStarted_) {
        (void)workers_.Shutdown();
        workersStarted_ = false;
    }

    extensions_ = nullptr;
    kinds_ = nullptr;
    commands_ = nullptr;
    notifications_ = nullptr;
    materials_ = nullptr;
}

void TextureGraphEditorRegistration::ReleaseNodes() noexcept {
    // 창을 닫아도 그래프 세션은 남아 등록부를 가리킨다. 셸이 끝났으면 세션도 이미 없다.
    GraphEditing* graphs = extensions_ != nullptr ? extensions_->Graphs() : nullptr;
    if (nodes_ && graphs != nullptr) {
        if (auto closed = graphs->CloseSessions(nodes_->Registry()); !closed) {
            Log::Error(LogEditorTextureGraph,
                       "The texture graph sessions could not be closed ({Error}); the node "
                       "registry is kept",
                       ErrorCodeName(closed.Error()));
            // 의도한 누수다. 세션이 가리키는 등록부를 부수지 않는다.
            (void)nodes_.Release();
        }
    }

    nodes_.Reset();
    visuals_.Reset();
}

Result<void> TextureGraphEditorRegistration::RegisterKind(const ModuleLease& lease) noexcept {
    TextureGraphEditorRegistration* self = this;
    auto kind = kinds_->Register(
        {.type = ObjectTypeIdOf<TextureGraph>(),
         .displayName = Text(KindText),
         .icon = KindIcon,
         .tint = ui::ThemeSlot::AccentRed,
         .categories = AssetCategoryBit(AssetCategory::Texture),
         .open = {},
         .create = AssetCreator::CreateLambda(
             [self](const AssetCreateArgs& args) noexcept { return self->Create(args); }),
         .createSection = Text(CreateSectionText),
         .lease = lease});
    if (!kind) {
        return Result<void>::Failure(kind.Error());
    }

    kind_ = Move(kind.Value());
    return Result<void>::Success();
}

Result<void> TextureGraphEditorRegistration::RegisterCommands(const ModuleLease& lease) noexcept {
    if (!commandSet_) {
        auto made = SharedPtr<ui::CommandSet>::TryMake(allocator_, allocator_);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        for (const CommandRow& row : CommandRows) {
            if (auto added = made.Value()->Add(row.id, Text(row.label), Text(row.toolTip), {},
                                               Text(CommandCategoryText));
                !added) {
                return added;
            }
        }

        commandSet_ = Move(made.Value());
    }

    // 부모는 단축키가 겹치는지 보는 범위다. 없으면 창도 열리지 않는다(Build의 NotReady).
    const ui::CommandSet* parent = commands_->FindSet(GraphEditorCommandSetName);
    if (auto parented = commandSet_->SetParent(parent); !parented) {
        return parented;
    }

    auto token = commands_->RegisterSet(TextureGraphEditorCommandSetName, *commandSet_, lease);
    if (!token) {
        return Result<void>::Failure(token.Error());
    }

    commandsToken_ = Move(token.Value());
    return Result<void>::Success();
}

Result<void> TextureGraphEditorRegistration::RegisterToolBar(MenuRegistry& menus,
                                                             const ModuleLease& lease) noexcept {
    auto owner = menus.CreateOwner("EditorTextureGraph", lease);
    if (!owner) {
        return Result<void>::Failure(owner.Error());
    }

    menuOwner_ = Move(owner.Value());
    for (const StringView section :
         {TextureGraphEditorExportSection, TextureGraphEditorPreviewSection,
          TextureGraphEditorGraphSection}) {
        if (auto added =
                menus.AddSection(menuOwner_, TextureGraphEditorToolBarName, {.name = section});
            !added) {
            return added;
        }
    }

    if (auto added = AddToolBarEntries(menus, menuOwner_); !added) {
        return added;
    }

    if (auto added = AddChannelEntries(menus, menuOwner_); !added) {
        return added;
    }

    return AddWireEntries(menus, menuOwner_);
}

Result<void> TextureGraphEditorRegistration::RegisterEditor(const ModuleLease& lease) noexcept {
    TextureGraphEditorRegistration* self = this;
    auto editor = extensions_->RegisterAssetEditor(
        ObjectTypeIdOf<TextureGraph>(),
        {.name = TextureGraphEditorName,
         .displayName = Text(EditorText),
         .make = AssetEditorFactory::CreateLambda(
             [self](const AssetEditorArgs& args) noexcept { return self->Make(args); }),
         .layoutVersion = LayoutVersion,
         .selfCheck = AssetEditorSelfCheck::CreateLambda(
             [self](ui::Element& content, const PanelSelfCheckContext& context) noexcept {
                 return self->SelfCheck(content, context);
             }),
         .lease = lease});
    if (!editor) {
        return Result<void>::Failure(editor.Error());
    }

    editor_ = Move(editor.Value());
    return Result<void>::Success();
}

Result<void> TextureGraphEditorRegistration::RegisterFrame(const ModuleLease& lease) noexcept {
    auto frame = extensions_->RegisterFrameExtension(
        {.owner = "EditorTextureGraph",
         .update = Delegate<void()>::CreateLambda([this]() noexcept { Tick(); }),
         .needsFrames = Delegate<bool()>::CreateLambda([this]() noexcept { return NeedsFrames(); }),
         .lease = lease});
    if (!frame) {
        return Result<void>::Failure(frame.Error());
    }

    frame_ = Move(frame.Value());
    return Result<void>::Success();
}

Result<void> TextureGraphEditorRegistration::EnsureNodes(NamePool* names) noexcept {
    if (nodes_) {
        return Result<void>::Success();
    }

    if (names == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto storage = allocator_.Allocate(sizeof(texturegraph::TextureGraphNodeRegistry),
                                       alignof(texturegraph::TextureGraphNodeRegistry));
    if (!storage) {
        return Result<void>::Failure(storage.Error());
    }

    UniquePtr<texturegraph::TextureGraphNodeRegistry, TextureGraphNodesDeleter> made(
        InitializeAt<texturegraph::TextureGraphNodeRegistry>(storage.Value(), allocator_, *names),
        TextureGraphNodesDeleter{&allocator_});
    if (auto ready = made->Initialize(); !ready) {
        Log::Error(LogEditorTextureGraph,
                   "The texture graph node registry could not be built ({Error})",
                   ErrorCodeName(ready.Error()));
        return ready;
    }

    auto visuals = MakeTextureGraphVisuals(allocator_, *made);
    if (!visuals) {
        return Result<void>::Failure(visuals.Error());
    }

    visuals_ = Move(visuals.Value());
    nodes_ = Move(made);
    return Result<void>::Success();
}

WorkerScheduler* TextureGraphEditorRegistration::EnsureWorkers() noexcept {
    if (workersStarted_) {
        return &workers_;
    }

    const uint32 processors = platform::LogicalProcessorCount();
    WorkerSchedulerConfig config;
    config.workerCount = math::Clamp(processors > 1 ? processors - 1 : 1u, 1u, MaxPreviewWorkers);
    if (auto started = workers_.Start(config); !started) {
        Log::Warning(LogEditorTextureGraph,
                     "The texture graph workers could not be started ({Error}); images are "
                     "computed on one thread",
                     ErrorCodeName(started.Error()));
        return nullptr;
    }

    workersStarted_ = true;
    return &workers_;
}

Result<AssetEditorContent>
TextureGraphEditorRegistration::Make(const AssetEditorArgs& args) noexcept {
    using Made = Result<AssetEditorContent>;
    if (args.details.assets == nullptr) {
        return Made::Failure(ErrorCode::InvalidArgument);
    }

    if (auto ready = EnsureNodes(args.details.assets->Packages().Registry().Names()); !ready) {
        return Made::Failure(ready.Error());
    }

    auto window = SharedPtr<TextureGraphEditorWindow>::TryMake(allocator_, allocator_);
    if (!window) {
        return Made::Failure(window.Error());
    }

    if (auto built =
            window.Value()->Build({.editor = &args,
                                   .commandSet = commandSet_,
                                   .nodes = nodes_.Get(),
                                   .visuals = visuals_,
                                   .notifications = notifications_,
                                   .scheduler = EnsureWorkers(),
                                   .materials = materials_,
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

    const SharedPtr<ui::DockManager>& docks = window.Value()->Docks();
    return Made::Success({.element = SharedPtr<ui::Element>(docks),
                          .commands = window.Value()->Commands(),
                          .elementCommands = window.Value()->ElementCommands(),
                          .docks = docks,
                          .release = Move(release.Value())});
}

Result<void> TextureGraphEditorRegistration::KeepWindow(
    const SharedPtr<TextureGraphEditorWindow>& window) noexcept {
    for (usize at = windows_.Size(); at > 0; --at) {
        if (!windows_[at - 1].Lock()) {
            (void)windows_.TryRemoveAt(at - 1);
        }
    }

    return windows_.TryPushBack(WeakPtr<TextureGraphEditorWindow>(window));
}

void TextureGraphEditorRegistration::Tick() noexcept {
    for (usize at = 0; at < windows_.Size(); ++at) {
        if (const SharedPtr<TextureGraphEditorWindow> window = windows_[at].Lock()) {
            window->Update();
        }
    }
}

bool TextureGraphEditorRegistration::NeedsFrames() const noexcept {
    for (const WeakPtr<TextureGraphEditorWindow>& weak : windows_) {
        const SharedPtr<TextureGraphEditorWindow> window = weak.Lock();
        if (window && window->NeedsFrames()) {
            return true;
        }
    }

    return false;
}

SharedPtr<TextureGraphEditorWindow>
TextureGraphEditorRegistration::WindowOf(const ui::Element& content) const noexcept {
    for (const WeakPtr<TextureGraphEditorWindow>& weak : windows_) {
        SharedPtr<TextureGraphEditorWindow> window = weak.Lock();
        if (window && window->Docks().Get() == &content) {
            return window;
        }
    }

    return {};
}

bool TextureGraphEditorRegistration::SelfCheck(ui::Element& content,
                                               const PanelSelfCheckContext& context) noexcept {
    if (const SharedPtr<TextureGraphEditorWindow> window = WindowOf(content)) {
        return window->SelfCheck(context);
    }

    Log::Error(LogEditorTextureGraph,
               "The texture graph editor self check got content it did not make");
    return false;
}

Result<AssetId> TextureGraphEditorRegistration::Create(const AssetCreateArgs& args) noexcept {
    EditorAssetSession* session = extensions_ != nullptr ? extensions_->AssetSession() : nullptr;
    if (session == nullptr || !session->IsOpen()) {
        Log::Error(LogEditorTextureGraph,
                   "'{Path}' could not be created without an open editor asset session", args.path);
        return Result<AssetId>::Failure(ErrorCode::NotReady);
    }

    const auto init =
        AssetCreateInitializer::CreateLambda([this](const AssetCreateInitArgs& init) noexcept {
            if (auto ready = EnsureNodes(init.packages.Registry().Names()); !ready) {
                return ready;
            }

            return FillNewTextureGraph(nodes_->Registry(), init);
        });
    AssetOperationReport report(allocator_);
    const Result<void> created = session->CreateAsset(args.path, args.type, init, report);
    if (created) {
        return Result<AssetId>::Success(report.id);
    }

    Log::Error(LogEditorTextureGraph, "'{Path}' could not be created ({Error}, {Diagnostic})",
               args.path, ErrorCodeName(created.Error()),
               AssetDiagnosticName(report.diagnostic.code));
    ui::NotificationInfo info(allocator_);
    info.text = Text::Format(CreateFailedText, {{"Name", Text::FromValue(args.path)}});
    info.subText = Text::FromValue(ErrorCodeName(created.Error()));
    info.defaultState = ui::NotificationCompletionState::Fail;
    (void)notifications_->AddShowLogLink(info);
    (void)notifications_->Add(Move(info));
    return Result<AssetId>::Failure(created.Error());
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
