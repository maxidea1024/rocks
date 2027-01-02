#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "PlantGraphRegistration.h"

#include "../Graph/PlantGraphAsset.h"
#include "../Graph/PlantGraphVisuals.h"
#include "../PlantGraphEditorLog.h"
#include "PlantAssetCreation.h"
#include "PlantGraphCommands.h"
#include "PlantGraphOutputMenu.h"
#include "PlantGraphRangeMenu.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/GraphEditing/GraphEditing.h>
#include <EditorFramework/Commands/GenericCommandIds.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Menus/MenuSectionDesc.h>
#include <EditorFramework/Menus/MenuSectionFill.h>
#include <EditorFramework/Shell/AssetEditorMenuContext.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphEditorCommandIds.h>
#include <GraphView/GraphVisualRegistry.h>
#include <Localization/Loc.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Fatal.h>
#include <Platform/Thread.h>
#include <PlantGraph/PlantGraph.generated.h>
#include <PlantGraph/PlantGraph.h>
#include <PlantGraph/PlantGraphInstance.generated.h>
#include <PlantGraph/PlantGraphInstance.h>
#include <PlantGraphEditor/PlantGraphEditorIds.h>
#include <PlantGraphTools/Graph/PlantGraphNodeRegistry.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiCore/ThemeColors.h>
#include <UiFramework/Application/Commands.h>

namespace rocks::plant {

namespace {

constexpr TextLiteral KindText = Loc("AssetKind.PlantGraph", "Plant Graph");
constexpr TextLiteral EditorText = Loc("PlantGraphEditor.Name", "Plant Graph Editor");
constexpr TextLiteral OutputText = Loc("PlantGraphEditor.Menu.Output", "Output");
constexpr TextLiteral RangeText = Loc("PlantGraphEditor.ToolBar.Range", "Color Range");
constexpr TextLiteral InstanceKindText =
    Loc("AssetKind.PlantGraphInstance", "Plant Graph Instance");
constexpr TextLiteral InstanceEditorText =
    Loc("PlantGraphEditor.Instance.EditorName", "Plant Graph Instance Editor");

constexpr ui::VectorImageKey KindIcon = ui::VectorImageKey::FromPath("PlantGraphEditor/PlantGraph");
constexpr ui::VectorImageKey InstanceKindIcon =
    ui::VectorImageKey::FromPath("PlantGraphEditor/PlantGraphInstance");

// 기본 배치가 바뀌면 올린다. 저장한 옛 배치를 버린다.
constexpr uint32 LayoutVersion = 1;
constexpr uint32 InstanceLayoutVersion = 1;
// 식물 계산을 나눌 worker의 상한이다. 계산하는 스레드도 일하므로 코어 하나는 남긴다.
constexpr uint32 MaxPlantWorkers = 7;

// 닫힌 창을 치우고 새 창을 더한다. 오류: 할당 실패.
template <class Window>
Result<void> KeepWindow(Array<WeakPtr<Window>>& windows, const SharedPtr<Window>& window) noexcept {
    for (usize at = windows.Size(); at > 0; --at) {
        if (!windows[at - 1].Lock()) {
            (void)windows.TryRemoveAt(at - 1);
        }
    }

    return windows.TryPushBack(WeakPtr<Window>(window));
}

// 갱신하는 동안 목록이 늘 수 있다(Open Graph).
template <class Window>
void UpdateWindows(const Array<WeakPtr<Window>>& windows) noexcept {
    for (usize at = 0; at < windows.Size(); ++at) {
        if (const SharedPtr<Window> window = windows[at].Lock()) {
            window->Update();
        }
    }
}

template <class Window>
bool AnyNeedsFrames(const Array<WeakPtr<Window>>& windows) noexcept {
    for (const WeakPtr<Window>& weak : windows) {
        const SharedPtr<Window> window = weak.Lock();
        if (window && window->NeedsFrames()) {
            return true;
        }
    }

    return false;
}

template <class Window>
SharedPtr<Window> FindWindow(const Array<WeakPtr<Window>>& windows,
                             const ui::Element& content) noexcept {
    for (const WeakPtr<Window>& weak : windows) {
        SharedPtr<Window> window = weak.Lock();
        if (window && window->Docks().Get() == &content) {
            return window;
        }
    }

    return {};
}

} // namespace

void PlantGraphNodesDeleter::operator()(PlantGraphNodeRegistry* nodes) const noexcept {
    DestroyAt(nodes);
    if (!allocator->Deallocate(nodes)) {
        platform::Fatal("The plant graph node registry storage could not be released");
    }
}

PlantGraphRegistration::PlantGraphRegistration(Allocator& allocator) noexcept
    : allocator_(allocator), creation_(allocator), workers_(allocator), windows_(allocator),
      instances_(allocator) {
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
    creation_.Connect(shell.extensions, shell.notifications);
    navigator_.Start(shell.kinds,
                     PlantGraphNavigator::Reveal::CreateLambda(
                         [this](const PlantGraphPlace& place) noexcept { return Reveal(place); }));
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
    instanceEditor_.Reset();
    frame_.Reset();
    creation_.Release();
    navigator_.Stop();
    kind_.Reset();
    instanceKind_.Reset();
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
    auto instance =
        kinds_->Register({.type = ObjectTypeIdOf<PlantGraphInstance>(),
                          .displayName = Text(InstanceKindText),
                          .icon = InstanceKindIcon,
                          .tint = ui::ThemeSlot::AccentGreen,
                          .categories = editor::AssetCategoryBit(editor::AssetCategory::Foliage),
                          .open = {},
                          .create = editor::AssetCreator::CreateLambda(
                              [self](const editor::AssetCreateArgs& args) noexcept {
                                  return self->creation_.Create(args, {});
                              }),
                          .lease = lease});
    if (!instance) {
        return Result<void>::Failure(instance.Error());
    }

    instanceKind_ = Move(instance.Value());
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

    if (auto registered = RegisterPlantInstanceToolBar(menus, menuOwner_); !registered) {
        return registered;
    }

    if (auto registered = creation_.RegisterMenu(menus, menuOwner_); !registered) {
        return registered;
    }

    auto outputs = menus.AddDynamicSection(
        menuOwner_, PlantGraphEditorShowMenuName,
        {.name = PlantGraphEditorOutputSection, .heading = Text(OutputText)},
        {.menu = editor::MenuDynamicFill::CreateLambda(
             [this](ui::MenuBuilder& menu, const editor::MenuFillContext& context) noexcept {
                 const auto* const opened = context.Find<editor::AssetEditorMenuContext>();
                 return FillPlantGraphOutputMenu(allocator_,
                                                 opened != nullptr && opened->docks != nullptr
                                                     ? GraphWindowOf(*opened->docks)
                                                     : SharedPtr<PlantGraphWindow>(),
                                                 menu);
             })});
    if (!outputs) {
        return outputs;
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
                                                    : SharedPtr<PlantEditorWindow>(),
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
    auto instance = extensions_->RegisterAssetEditor(
        ObjectTypeIdOf<PlantGraphInstance>(),
        {.name = PlantInstanceEditorName,
         .displayName = Text(InstanceEditorText),
         .make = editor::AssetEditorFactory::CreateLambda(
             [self](const editor::AssetEditorArgs& args) noexcept {
                 return self->MakeInstance(args);
             }),
         .layoutVersion = InstanceLayoutVersion,
         .selfCheck = editor::AssetEditorSelfCheck::CreateLambda(
             [self](ui::Element& content, const editor::PanelSelfCheckContext& context) noexcept {
                 return self->SelfCheck(content, context);
             }),
         .lease = lease});
    if (!instance) {
        return Result<void>::Failure(instance.Error());
    }

    instanceEditor_ = Move(instance.Value());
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
             .notifications = notifications_,
             .navigator = &navigator_});
        !built) {
        return Made::Failure(built.Error());
    }

    // 여기부터 실패하면 창이 부서지며 내용을 놓는다.
    if (auto kept = KeepWindow(windows_, window.Value()); !kept) {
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

Result<editor::AssetEditorContent>
PlantGraphRegistration::MakeInstance(const editor::AssetEditorArgs& args) noexcept {
    using Made = Result<editor::AssetEditorContent>;
    if (args.details.assets == nullptr) {
        return Made::Failure(ErrorCode::InvalidArgument);
    }

    if (auto ready = EnsureNodes(args.details.assets->Packages().Registry().Names()); !ready) {
        return Made::Failure(ready.Error());
    }

    auto window = SharedPtr<PlantInstanceWindow>::TryMake(allocator_, allocator_);
    if (!window) {
        return Made::Failure(window.Error());
    }

    if (auto built = window.Value()->Build({.editor = &args,
                                            .extensions = extensions_,
                                            .commandSet = commandSet_,
                                            .nodes = nodes_.Get(),
                                            .scheduler = EnsureWorkers(),
                                            .kinds = kinds_,
                                            .viewports = viewports_,
                                            .notifications = notifications_,
                                            .navigator = &navigator_});
        !built) {
        return Made::Failure(built.Error());
    }

    if (auto kept = KeepWindow(instances_, window.Value()); !kept) {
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
                          .docks = docks,
                          .release = Move(release.Value())});
}

void PlantGraphRegistration::Tick() noexcept {
    UpdateWindows(windows_);
    UpdateWindows(instances_);
}

bool PlantGraphRegistration::NeedsFrames() const noexcept {
    return AnyNeedsFrames(windows_) || AnyNeedsFrames(instances_);
}

SharedPtr<PlantGraphWindow>
PlantGraphRegistration::GraphWindowOf(const ui::Element& content) const noexcept {
    return FindWindow(windows_, content);
}

SharedPtr<PlantInstanceWindow>
PlantGraphRegistration::InstanceWindowOf(const ui::Element& content) const noexcept {
    return FindWindow(instances_, content);
}

SharedPtr<PlantEditorWindow>
PlantGraphRegistration::WindowOf(const ui::Element& content) const noexcept {
    SharedPtr<PlantEditorWindow> found(FindWindow(windows_, content));
    return found ? Move(found) : SharedPtr<PlantEditorWindow>(FindWindow(instances_, content));
}

bool PlantGraphRegistration::Reveal(const PlantGraphPlace& place) noexcept {
    for (const WeakPtr<PlantGraphWindow>& weak : windows_) {
        const SharedPtr<PlantGraphWindow> window = weak.Lock();
        // 닫힌 창의 캔버스에는 모델이 없다.
        if (window && window->Asset() == place.asset && window->Canvas() != nullptr &&
            window->Canvas()->Model()) {
            const Guid nodes[] = {place.node};
            return window->Canvas()->ShowNodes(place.graph, nodes);
        }
    }

    return false;
}

bool PlantGraphRegistration::SelfCheck(ui::Element& content,
                                       const editor::PanelSelfCheckContext& context) noexcept {
    if (const SharedPtr<PlantEditorWindow> window = WindowOf(content)) {
        return window->SelfCheck(context);
    }

    Log::Error(LogPlantGraphEditor,
               "The plant graph editor self check got content it did not make");
    return false;
}

Result<AssetId> PlantGraphRegistration::Create(const editor::AssetCreateArgs& args) noexcept {
    const auto init = editor::AssetCreateInitializer::CreateLambda(
        [this](const editor::AssetCreateInitArgs& made) noexcept {
            if (auto ready = EnsureNodes(made.packages.Registry().Names()); !ready) {
                return ready;
            }

            return FillNewPlantGraph(nodes_->Registry(), made);
        });
    return CreatePlantAsset(allocator_, extensions_, notifications_, args, init);
}

} // namespace rocks::plant

#endif // ROCKS_WITH_EDITOR_DATA
