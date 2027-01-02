#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "PlantGraphRegistration.h"

#include "../Graph/PlantGraphAsset.h"
#include "../Graph/PlantGraphVisuals.h"
#include "../PlantGraphEditorLog.h"
#include "PlantGraphCommands.h"
#include "PlantGraphRangeMenu.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/AssetOperationReport.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/GraphEditing/GraphEditing.h>
#include <EditorFramework/Commands/GenericCommandIds.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Menus/MenuSectionDesc.h>
#include <EditorFramework/Menus/MenuSectionFill.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <EditorFramework/Shell/AssetEditorMenuContext.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <GraphView/GraphEditorCommandIds.h>
#include <GraphView/GraphVisualRegistry.h>
#include <Localization/Loc.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Fatal.h>
#include <Platform/Thread.h>
#include <PlantGraph/PlantGraph.generated.h>
#include <PlantGraph/PlantGraph.h>
#include <PlantGraphEditor/PlantGraphEditorIds.h>
#include <PlantGraphTools/Graph/PlantGraphNodeRegistry.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiCore/ThemeColors.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Notifications/NotificationInfo.h>

namespace rocks::plant {

namespace {

constexpr TextLiteral KindText = Loc("AssetKind.PlantGraph", "Plant Graph");
constexpr TextLiteral EditorText = Loc("PlantGraphEditor.Name", "Plant Graph Editor");
constexpr TextLiteral RangeText = Loc("PlantGraphEditor.ToolBar.Range", "Color Range");
constexpr TextLiteral CreateFailedText =
    Loc("PlantGraphEditor.CreateFailed", "{Name} could not be created");

constexpr ui::VectorImageKey KindIcon = ui::VectorImageKey::FromPath("PlantGraphEditor/PlantGraph");

// 기본 배치가 바뀌면 올린다. 저장한 옛 배치를 버린다.
constexpr uint32 LayoutVersion = 1;
// 식물 계산을 나눌 worker의 상한이다. 계산하는 스레드도 일하므로 코어 하나는 남긴다.
constexpr uint32 MaxPlantWorkers = 7;

} // namespace

void PlantGraphNodesDeleter::operator()(PlantGraphNodeRegistry* nodes) const noexcept {
    DestroyAt(nodes);
    if (!allocator->Deallocate(nodes)) {
        platform::Fatal("The plant graph node registry storage could not be released");
    }
}

PlantGraphRegistration::PlantGraphRegistration(Allocator& allocator) noexcept
    : allocator_(allocator), workers_(allocator), windows_(allocator) {
}

PlantGraphRegistration::~PlantGraphRegistration() noexcept {
    Release();
}

Result<void> PlantGraphRegistration::Register(const Shell& shell,
                                              const ModuleLease& lease) noexcept {
    if (extensions_ != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    extensions_ = &shell.extensions;
    kinds_ = &shell.kinds;
    commands_ = &shell.commands;
    notifications_ = &shell.notifications;
    viewports_ = shell.viewports;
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
        Log::Error(LogPlantGraphEditor, "The plant graph editor could not be registered ({Error})",
                   ErrorCodeName(registered.Error()));
        Release();
    }

    return registered;
}

void PlantGraphRegistration::Release() noexcept {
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
    viewports_ = nullptr;
}

void PlantGraphRegistration::ReleaseNodes() noexcept {
    // 창을 닫아도 그래프 세션은 남아 등록부를 가리킨다. 셸이 끝났으면 세션도 이미 없다.
    editor::GraphEditing* graphs = extensions_ != nullptr ? extensions_->Graphs() : nullptr;
    if (nodes_ && graphs != nullptr) {
        if (auto closed = graphs->CloseSessions(nodes_->Registry()); !closed) {
            Log::Error(LogPlantGraphEditor,
                       "The plant graph sessions could not be closed ({Error}); the node "
                       "registry is kept",
                       ErrorCodeName(closed.Error()));
            // 의도한 누수다. 세션이 가리키는 등록부를 부수지 않는다.
            (void)nodes_.Release();
        }
    }

    nodes_.Reset();
    visuals_.Reset();
}

Result<void> PlantGraphRegistration::RegisterKind(const ModuleLease& lease) noexcept {
    PlantGraphRegistration* self = this;
    auto kind = kinds_->Register(
        {.type = ObjectTypeIdOf<PlantGraph>(),
         .displayName = Text(KindText),
         .icon = KindIcon,
         .tint = ui::ThemeSlot::AccentGreen,
         .categories = editor::AssetCategoryBit(editor::AssetCategory::Foliage),
         .open = {},
         .create = editor::AssetCreator::CreateLambda(
             [self](const editor::AssetCreateArgs& args) noexcept { return self->Create(args); }),
         .lease = lease});
    if (!kind) {
        return Result<void>::Failure(kind.Error());
    }

    kind_ = Move(kind.Value());
    return Result<void>::Success();
}

Result<void> PlantGraphRegistration::RegisterCommands(const ModuleLease& lease) noexcept {
    if (!commandSet_) {
        auto made = SharedPtr<ui::CommandSet>::TryMake(allocator_, allocator_);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        if (auto defined = DefinePlantGraphCommands(*made.Value()); !defined) {
            return defined;
        }

        commandSet_ = Move(made.Value());
    }

    // 부모는 단축키가 겹치는지 보는 범위다. 없으면 창도 열리지 않는다(Build의 NotReady).
    const ui::CommandSet* parent = commands_->FindSet(editor::GraphEditorCommandSetName);
    if (auto parented = commandSet_->SetParent(parent); !parented) {
        return parented;
    }

    auto token = commands_->RegisterSet(PlantGraphEditorCommandSetName, *commandSet_, lease);
    if (!token) {
        return Result<void>::Failure(token.Error());
    }

    commandsToken_ = Move(token.Value());
    return Result<void>::Success();
}

Result<void> PlantGraphRegistration::RegisterToolBar(editor::MenuRegistry& menus,
                                                     const ModuleLease& lease) noexcept {
    auto owner = menus.CreateOwner("PlantGraphEditor", lease);
    if (!owner) {
        return Result<void>::Failure(owner.Error());
    }

    menuOwner_ = Move(owner.Value());
    if (auto registered = RegisterPlantGraphToolBar(menus, menuOwner_); !registered) {
        return registered;
    }

    return menus.AddDynamicSection(
        menuOwner_, PlantGraphEditorColorMenuName,
        {.name = PlantGraphEditorRangeSection, .heading = Text(RangeText)},
        {.menu = editor::MenuDynamicFill::CreateLambda(
             [this](ui::MenuBuilder& menu, const editor::MenuFillContext& context) noexcept {
                 const auto* const opened = context.Find<editor::AssetEditorMenuContext>();
                 // 메뉴 편집기의 미리 보기에는 창이 없다.
                 return FillPlantGraphRangeMenu(allocator_,
                                                opened != nullptr && opened->docks != nullptr
                                                    ? WindowOf(*opened->docks)
                                                    : SharedPtr<PlantGraphWindow>(),
                                                menu);
             })});
}

Result<void> PlantGraphRegistration::RegisterEditor(const ModuleLease& lease) noexcept {
    PlantGraphRegistration* self = this;
    auto editor = extensions_->RegisterAssetEditor(
        ObjectTypeIdOf<PlantGraph>(),
        {.name = PlantGraphEditorName,
         .displayName = Text(EditorText),
         .make = editor::AssetEditorFactory::CreateLambda(
             [self](const editor::AssetEditorArgs& args) noexcept { return self->Make(args); }),
         .layoutVersion = LayoutVersion,
         .selfCheck = editor::AssetEditorSelfCheck::CreateLambda(
             [self](ui::Element& content, const editor::PanelSelfCheckContext& context) noexcept {
                 return self->SelfCheck(content, context);
             }),
         .lease = lease});
    if (!editor) {
        return Result<void>::Failure(editor.Error());
    }

    editor_ = Move(editor.Value());
    return Result<void>::Success();
}

Result<void> PlantGraphRegistration::RegisterFrame(const ModuleLease& lease) noexcept {
    auto frame = extensions_->RegisterFrameExtension(
        {.owner = "PlantGraphEditor",
         .update = Delegate<void()>::CreateLambda([this]() noexcept { Tick(); }),
         .needsFrames = Delegate<bool()>::CreateLambda([this]() noexcept { return NeedsFrames(); }),
         .lease = lease});
    if (!frame) {
        return Result<void>::Failure(frame.Error());
    }

    frame_ = Move(frame.Value());
    return Result<void>::Success();
}

Result<void> PlantGraphRegistration::EnsureNodes(NamePool* names) noexcept {
    if (nodes_) {
        return Result<void>::Success();
    }

    if (names == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto storage =
        allocator_.Allocate(sizeof(PlantGraphNodeRegistry), alignof(PlantGraphNodeRegistry));
    if (!storage) {
        return Result<void>::Failure(storage.Error());
    }

    UniquePtr<PlantGraphNodeRegistry, PlantGraphNodesDeleter> made(
        InitializeAt<PlantGraphNodeRegistry>(storage.Value(), allocator_, *names),
        PlantGraphNodesDeleter{&allocator_});
    if (auto ready = made->Initialize(); !ready) {
        Log::Error(LogPlantGraphEditor,
                   "The plant graph node registry could not be built ({Error})",
                   ErrorCodeName(ready.Error()));
        return ready;
    }

    auto visuals = MakePlantGraphVisuals(allocator_, *made);
    if (!visuals) {
        return Result<void>::Failure(visuals.Error());
    }

    visuals_ = Move(visuals.Value());
    nodes_ = Move(made);
    return Result<void>::Success();
}

WorkerScheduler* PlantGraphRegistration::EnsureWorkers() noexcept {
    if (workersStarted_) {
        return &workers_;
    }

    const uint32 processors = platform::LogicalProcessorCount();
    WorkerSchedulerConfig config;
    config.workerCount = math::Clamp(processors > 1 ? processors - 1 : 1u, 1u, MaxPlantWorkers);
    if (auto started = workers_.Start(config); !started) {
        Log::Warning(LogPlantGraphEditor,
                     "The plant graph workers could not be started ({Error}); plants are "
                     "computed on one thread",
                     ErrorCodeName(started.Error()));
        return nullptr;
    }

    workersStarted_ = true;
    return &workers_;
}

Result<editor::AssetEditorContent>
PlantGraphRegistration::Make(const editor::AssetEditorArgs& args) noexcept {
    using Made = Result<editor::AssetEditorContent>;
    if (args.details.assets == nullptr) {
        return Made::Failure(ErrorCode::InvalidArgument);
    }

    if (auto ready = EnsureNodes(args.details.assets->Packages().Registry().Names()); !ready) {
        return Made::Failure(ready.Error());
    }

    auto window = SharedPtr<PlantGraphWindow>::TryMake(allocator_, allocator_);
    if (!window) {
        return Made::Failure(window.Error());
    }

    if (auto built = window.Value()->Build(
            {.editor = &args,
             .extensions = extensions_,
             .commandSet = commandSet_,
             .nodes = nodes_.Get(),
             .visuals = visuals_,
             .scheduler = EnsureWorkers(),
             .generic = commands_->FindSet(editor::GenericCommandSetName),
             .graphEditor = commands_->FindSet(editor::GraphEditorCommandSetName),
             .viewports = viewports_,
             .notifications = notifications_});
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

Result<void>
PlantGraphRegistration::KeepWindow(const SharedPtr<PlantGraphWindow>& window) noexcept {
    for (usize at = windows_.Size(); at > 0; --at) {
        if (!windows_[at - 1].Lock()) {
            (void)windows_.TryRemoveAt(at - 1);
        }
    }

    return windows_.TryPushBack(WeakPtr<PlantGraphWindow>(window));
}

void PlantGraphRegistration::Tick() noexcept {
    for (usize at = 0; at < windows_.Size(); ++at) {
        if (const SharedPtr<PlantGraphWindow> window = windows_[at].Lock()) {
            window->Update();
        }
    }
}

bool PlantGraphRegistration::NeedsFrames() const noexcept {
    for (const WeakPtr<PlantGraphWindow>& weak : windows_) {
        const SharedPtr<PlantGraphWindow> window = weak.Lock();
        if (window && window->NeedsFrames()) {
            return true;
        }
    }

    return false;
}

SharedPtr<PlantGraphWindow>
PlantGraphRegistration::WindowOf(const ui::Element& content) const noexcept {
    for (const WeakPtr<PlantGraphWindow>& weak : windows_) {
        SharedPtr<PlantGraphWindow> window = weak.Lock();
        if (window && window->Docks().Get() == &content) {
            return window;
        }
    }

    return {};
}

bool PlantGraphRegistration::SelfCheck(ui::Element& content,
                                       const editor::PanelSelfCheckContext& context) noexcept {
    if (const SharedPtr<PlantGraphWindow> window = WindowOf(content)) {
        return window->SelfCheck(context);
    }

    Log::Error(LogPlantGraphEditor,
               "The plant graph editor self check got content it did not make");
    return false;
}

Result<AssetId> PlantGraphRegistration::Create(const editor::AssetCreateArgs& args) noexcept {
    editor::EditorAssetSession* session =
        extensions_ != nullptr ? extensions_->AssetSession() : nullptr;
    if (session == nullptr || !session->IsOpen()) {
        Log::Error(LogPlantGraphEditor,
                   "'{Path}' could not be created without an open editor asset session", args.path);
        return Result<AssetId>::Failure(ErrorCode::NotReady);
    }

    const auto init = editor::AssetCreateInitializer::CreateLambda(
        [this](const editor::AssetCreateInitArgs& init) noexcept {
            if (auto ready = EnsureNodes(init.packages.Registry().Names()); !ready) {
                return ready;
            }

            return FillNewPlantGraph(nodes_->Registry(), init);
        });
    editor::AssetOperationReport report(allocator_);
    const Result<void> created = session->CreateAsset(args.path, args.type, init, report);
    if (created) {
        return Result<AssetId>::Success(report.id);
    }

    Log::Error(LogPlantGraphEditor, "'{Path}' could not be created ({Error}, {Diagnostic})",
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

} // namespace rocks::plant

#endif // ROCKS_WITH_EDITOR_DATA
