#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialInstanceRegistration.h"

#include "../Apply/MaterialApplyFlow.h"
#include "../EditorMaterialLog.h"
#include "../Functions/MaterialFunctionInstanceSettings.h"
#include "../MaterialEditorIcons.h"
#include "../PlatformStats/MaterialPlatformChoice.h"
#include "../PlatformStats/MaterialPlatforms.h"
#include "../Preview/MaterialEditorPreferences.h"
#include "../Preview/MaterialPreview.h"
#include "MaterialHierarchyMenu.h"
#include "MaterialInstanceCreation.h"
#include "MaterialInstancePreview.h"
#include "MaterialInstanceWindow.h"

#include <AssetCooker/EditorDependencyOpener.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <EditorBackend/AssetEditing/AssetOperationReport.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/Menus/MenuEntryDesc.h>
#include <EditorFramework/Menus/MenuFillContext.h>
#include <EditorFramework/Menus/MenuSectionDesc.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <EditorFramework/Panels/PanelIcons.h>
#include <EditorFramework/Shell/AssetCategory.h>
#include <EditorFramework/Shell/AssetContextMenuContext.h>
#include <EditorFramework/Shell/AssetEditorMenuContext.h>
#include <EditorFramework/Shell/AssetInlineCreateArgs.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <EditorFramework/Shell/AssetPreSaveExtension.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <EditorFramework/Shell/ShellAssetBrowsing.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EditorMaterial/MaterialEditorIds.h>
#include <EditorViewport/EditorPreviewViewport.h>
#include <Localization/Loc.h>
#include <Material/MaterialFunctionInstance.generated.h>
#include <Material/MaterialFunctionInstance.h>
#include <Material/MaterialInstance.generated.h>
#include <Material/MaterialInstance.h>
#include <MaterialCook/MaterialCookCatalog.h>
#include <MaterialCook/MaterialCookGatherContext.h>
#include <MaterialCook/MaterialReferenceSync.h>
#include <MaterialSchema/MaterialNodeLibrary.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>
#include <Platform/File.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiCore/ThemeColors.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Notifications/NotificationInfo.h>
#include <UiFramework/Text/CommonText.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral InstanceKindText = Loc("AssetKind.MaterialInstance", "Material Instance");
constexpr TextLiteral FunctionInstanceKindText =
    Loc("AssetKind.MaterialFunctionInstance", "Material Function Instance");
constexpr TextLiteral FunctionInstanceCreateSection =
    Loc("AssetKind.MaterialMenu.Advanced", "Advanced");
constexpr ui::VectorImageKey InstanceKindIcon =
    ui::VectorImageKey::FromPath("AssetBrowser/MaterialInstance");
constexpr TextLiteral InstanceEditorText =
    Loc("MaterialEditor.Instance.Name", "Material Instance Editor");
constexpr TextLiteral InstanceShowInactiveText =
    Loc("MaterialEditor.Instance.ShowInactive", "Show Inactive");
constexpr TextLiteral InstanceShowInactiveToolTip =
    Loc("MaterialEditor.Instance.ShowInactiveToolTip",
        "Show the material instance parameters currently hidden behind static switches.");
constexpr TextLiteral InstancePlatformStatsText =
    Loc("MaterialEditor.Commands.PlatformStats", "Platform Stats");
constexpr TextLiteral InstancePlatformStatsToolTip =
    Loc("MaterialEditor.Instance.PlatformStatsToolTip",
        "Show or hide the stats of the material instance on each platform");
constexpr TextLiteral InstanceCreateFailedText =
    Loc("MaterialEditor.CreateFailed", "Failed to create asset");
constexpr TextLiteral InstanceCreateMenuText =
    Loc("MaterialEditor.Instance.CreateMenu", "Create Material Instance");
constexpr TextLiteral InstanceCreateMenuToolTip =
    Loc("MaterialEditor.Instance.CreateMenuToolTip",
        "Creates a parameterized material using this material as a base.");
constexpr TextLiteral FunctionInstanceCreateMenuText =
    Loc("MaterialEditor.FunctionInstance.CreateMenu", "Create Function Instance");
constexpr TextLiteral LayerInstanceCreateMenuText =
    Loc("MaterialEditor.FunctionInstance.CreateLayerMenu", "Create Layer Instance");
constexpr TextLiteral BlendInstanceCreateMenuText =
    Loc("MaterialEditor.FunctionInstance.CreateBlendMenu", "Create Blend Instance");
constexpr TextLiteral FunctionInstanceCreateMenuToolTip =
    Loc("MaterialEditor.FunctionInstance.CreateMenuToolTip",
        "Creates a parameterized function using this function as a base.");
constexpr TextLiteral InstanceApplyToolTip =
    Loc("MaterialEditor.FunctionInstance.ApplyToolTip",
        "Apply the changes to the materials that use this function instance");
// 함수 인스턴스 창의 배치다. 머티리얼 인스턴스 창과 탭이 다르다.
constexpr StringView FunctionInstanceLayoutVariant = "FunctionInstance";
// 기본 배치를 바꾸면 올린다.
constexpr uint32 InstanceLayoutVersion = 1;
constexpr StringView InstanceMenuOwnerName = "EditorMaterialInstance";
// UE의 에셋 메뉴에서 종류의 동작이 서는 묶음이다. 메뉴의 맨 위다.
constexpr StringView InstanceMenuSection = "GetAssetActions";

struct InstanceMenuRow {
    StringView menu;
    TextLiteral heading;
    // 함수 인스턴스를 만든다.
    bool isFunction = false;
};

constexpr InstanceMenuRow InstanceMenuRows[] = {
    {"AssetBrowser.AssetContextMenu.Material",
     Loc("MaterialEditor.Instance.MaterialActions", "Material Actions")},
    {"AssetBrowser.AssetContextMenu.MaterialInstance",
     Loc("MaterialEditor.Instance.InstanceActions", "Material Instance Actions")},
    {"AssetBrowser.AssetContextMenu.MaterialFunction",
     Loc("MaterialEditor.FunctionInstance.FunctionActions", "Material Function Actions"), true},
    {"AssetBrowser.AssetContextMenu.MaterialFunctionInstance",
     Loc("MaterialEditor.FunctionInstance.InstanceActions", "Material Function Instance Actions"),
     true},
};

} // namespace

MaterialInstanceRegistration::MaterialInstanceRegistration(Allocator& allocator) noexcept
    : allocator_(allocator), windows_(allocator) {
}

MaterialInstanceRegistration::~MaterialInstanceRegistration() noexcept {
    Release();
}

Result<void> MaterialInstanceRegistration::Register(Shell&& shell, ModuleLease lease) noexcept {
    if (shell_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto kept = UniquePtr<Shell>::TryMake(allocator_, Move(shell));
    if (!kept) {
        return Result<void>::Failure(kept.Error());
    }

    shell_ = Move(kept.Value());
    Result<void> registered = RegisterAll(lease);
    if (!registered) {
        Log::Error(LogEditorMaterial,
                   "The material instance editor could not be registered ({Error})",
                   ErrorCodeName(registered.Error()));
        Release();
    }

    return registered;
}

Result<void> MaterialInstanceRegistration::RegisterAll(const ModuleLease& lease) noexcept {
    if (auto commands = RegisterCommands(lease); !commands) {
        return commands;
    }

    if (auto menus = RegisterMenus(lease); !menus) {
        return menus;
    }

    if (auto kinds = RegisterKinds(lease); !kinds) {
        return kinds;
    }

    MaterialInstanceRegistration* self = this;
    const TypeId type = ObjectTypeIdOf<MaterialInstance>();
    // 함수 인스턴스도 같은 창에서 고친다(UE FMaterialInstanceEditor).
    const TypeId editedTypes[] = {type, ObjectTypeIdOf<MaterialFunctionInstance>()};
    auto editor = shell_->extensions.RegisterAssetEditor(
        Span<const TypeId>(editedTypes),
        {.name = MaterialInstanceEditorName,
         .displayName = Text(InstanceEditorText),
         .make = AssetEditorFactory::CreateLambda(
             [self](const AssetEditorArgs& args) noexcept { return self->Make(args); }),
         .layoutVersion = InstanceLayoutVersion,
         .selfCheck = AssetEditorSelfCheck::CreateLambda(
             [self](ui::Element& content, const PanelSelfCheckContext& context) noexcept {
                 return self->SelfCheck(content, context);
             }),
         .lease = lease});
    if (!editor) {
        return Result<void>::Failure(editor.Error());
    }

    editor_ = Move(editor.Value());
    auto preSave = shell_->extensions.RegisterAssetPreSave(
        {.type = type,
         .hook = AssetPreSaveHook::CreateLambda([](const AssetPreSaveArgs& args) noexcept {
             return MaterialInstanceRegistration::SyncReferences(args);
         }),
         .lease = lease});
    if (!preSave) {
        return Result<void>::Failure(preSave.Error());
    }

    preSave_ = Move(preSave.Value());
    return Result<void>::Success();
}

Result<void> MaterialInstanceRegistration::RegisterKinds(const ModuleLease& lease) noexcept {
    MaterialInstanceRegistration* self = this;
    const auto creator = [self](TypeId type) noexcept {
        return AssetCreator::CreateLambda([self, type](const AssetCreateArgs& args) noexcept {
            return self->Create(args, AssetId{}, type);
        });
    };
    const TypeId instance = ObjectTypeIdOf<MaterialInstance>();
    auto kind = shell_->kinds.Register({.type = instance,
                                        .displayName = Text(InstanceKindText),
                                        .icon = InstanceKindIcon,
                                        .tint = ui::ThemeSlot::AccentGreen,
                                        .categories = AssetCategoryBit(AssetCategory::Basic) |
                                                      AssetCategoryBit(AssetCategory::Material),
                                        .create = creator(instance),
                                        .lease = lease});
    if (!kind) {
        return Result<void>::Failure(kind.Error());
    }

    kind_ = Move(kind.Value());
    // 부모가 없는 인스턴스는 쓰임도 없으므로 레이어와 혼합의 줄을 따로 두지 않는다. 쓰임은 고른
    // 부모가 정한다.
    const TypeId functionInstance = ObjectTypeIdOf<MaterialFunctionInstance>();
    auto functionKind =
        shell_->kinds.Register({.type = functionInstance,
                                .displayName = Text(FunctionInstanceKindText),
                                .icon = InstanceKindIcon,
                                .tint = ui::ThemeSlot::AccentGreen,
                                .categories = AssetCategoryBit(AssetCategory::Material),
                                .create = creator(functionInstance),
                                .createSection = Text(FunctionInstanceCreateSection),
                                .lease = lease});
    if (!functionKind) {
        return Result<void>::Failure(functionKind.Error());
    }

    functionKind_ = Move(functionKind.Value());
    return Result<void>::Success();
}

Result<void> MaterialInstanceRegistration::RegisterCommands(const ModuleLease& lease) noexcept {
    // 셋은 한 번 만든다(열린 창의 명령 목록이 같은 셋을 쥔다).
    if (!commandSet_) {
        auto made = SharedPtr<ui::CommandSet>::TryMake(allocator_, allocator_);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        if (auto added = made.Value()->Add(MaterialInstanceEditorShowInactiveCommand,
                                           InstanceShowInactiveText, InstanceShowInactiveToolTip,
                                           ui::CommandChords{}, InstanceEditorText);
            !added) {
            return added;
        }

        if (auto added = made.Value()->Add(MaterialInstanceEditorPlatformStatsCommand,
                                           InstancePlatformStatsText, InstancePlatformStatsToolTip,
                                           ui::CommandChords{}, InstanceEditorText);
            !added) {
            return added;
        }

        if (auto added =
                made.Value()->Add(MaterialInstanceEditorApplyCommand, ui::CommonText::Apply,
                                  InstanceApplyToolTip, ui::CommandChords{}, InstanceEditorText);
            !added) {
            return added;
        }

        commandSet_ = Move(made.Value());
    }

    auto token =
        shell_->commands.RegisterSet(MaterialInstanceEditorCommandSetName, *commandSet_, lease);
    if (!token) {
        return Result<void>::Failure(token.Error());
    }

    commandsToken_ = Move(token.Value());
    return Result<void>::Success();
}

Result<void> MaterialInstanceRegistration::RegisterMenus(const ModuleLease& lease) noexcept {
    MenuRegistry& menus = shell_->menus;
    auto owner = menus.CreateOwner(InstanceMenuOwnerName, lease);
    if (!owner) {
        return Result<void>::Failure(owner.Error());
    }

    // 툴바는 host가 창을 열 때 등록한다(등록 전 이름에도 더한다).
    Result<void> added = menus.AddSection(owner.Value(), MaterialInstanceEditorToolBarName,
                                          {.name = MaterialInstanceEditorToolsSection});
    if (added) {
        added = menus.AddEntry(owner.Value(), MaterialInstanceEditorToolBarName,
                               MaterialInstanceEditorToolsSection,
                               {.kind = MenuEntryKind::Command,
                                .name = "Apply",
                                .action = {.icon = MaterialEditorApplyIcon},
                                .command = MaterialInstanceEditorApplyCommand,
                                .isShown = Delegate<bool(const MenuFillContext&)>::CreateLambda(
                                    [this](const MenuFillContext& context) noexcept {
                                        return IsFunctionWindow(context);
                                    })});
    }

    if (added) {
        added = menus.AddEntry(
            owner.Value(), MaterialInstanceEditorToolBarName, MaterialInstanceEditorToolsSection,
            {.kind = MenuEntryKind::Command,
             .name = "ShowInactive",
             .action = {.check = ui::MenuCheckKind::Check, .icon = MaterialEditorShowInactiveIcon},
             .command = MaterialInstanceEditorShowInactiveCommand});
    }

    if (added) {
        auto hierarchy = UniquePtr<MaterialHierarchyMenu>::TryMake(
            allocator_, allocator_,
            MaterialHierarchyMenu::Shell{.extensions = shell_->extensions,
                                         .kinds = shell_->kinds,
                                         .notifications = shell_->notifications});
        if (hierarchy) {
            hierarchy_ = Move(hierarchy.Value());
            added = hierarchy_->Register(menus, owner.Value(),
                                         {.toolBar = MaterialInstanceEditorToolBarName,
                                          .section = MaterialInstanceEditorToolsSection,
                                          .menu = MaterialInstanceEditorHierarchyMenuName,
                                          .showsParents = true});
        } else {
            added = Result<void>::Failure(hierarchy.Error());
        }
    }

    if (added) {
        added = menus.AddSection(owner.Value(), MaterialInstanceEditorToolBarName,
                                 {.name = MaterialInstanceEditorStatsSection});
    }

    if (added) {
        added = menus.AddEntry(
            owner.Value(), MaterialInstanceEditorToolBarName, MaterialInstanceEditorStatsSection,
            {.kind = MenuEntryKind::Command,
             .name = "PlatformStats",
             .action = {.check = ui::MenuCheckKind::Check, .icon = panel_icons::PlatformStats},
             .command = MaterialInstanceEditorPlatformStatsCommand,
             .isShown = Delegate<bool(const MenuFillContext&)>::CreateLambda(
                 [this](const MenuFillContext& context) noexcept {
                     return !IsFunctionWindow(context);
                 })});
    }

    MaterialInstanceRegistration* self = this;
    for (const InstanceMenuRow& row : InstanceMenuRows) {
        if (added) {
            const TypeId made = row.isFunction ? ObjectTypeIdOf<MaterialFunctionInstance>()
                                               : ObjectTypeIdOf<MaterialInstance>();
            added = menus.AddDynamicSection(
                owner.Value(), row.menu,
                {.name = InstanceMenuSection,
                 .heading = Text(row.heading),
                 .insert = {.position = MenuInsertPosition::First}},
                {.menu = MenuDynamicFill::CreateLambda(
                     [self, made](ui::MenuBuilder& menu, const MenuFillContext& context) noexcept {
                         return self->FillAssetMenu(menu, context, made);
                     })});
        }
    }

    if (added) {
        menuOwner_ = Move(owner.Value());
    }

    return added;
}

void MaterialInstanceRegistration::Release() noexcept {
    naming_.Reset();
    // 편집기 등록을 먼저 놓는다(host가 창 내용을 놓는다).
    editor_.Reset();
    preSave_.Reset();
    kind_.Reset();
    functionKind_.Reset();
    menuOwner_.Reset();
    hierarchy_.Reset();
    commandsToken_.Reset();
    windows_.Clear();
    shell_.Reset();
}

void MaterialInstanceRegistration::Tick() noexcept {
    for (const WeakPtr<MaterialInstanceWindow>& weak : windows_) {
        if (const SharedPtr<MaterialInstanceWindow> window = weak.Lock()) {
            window->Update();
        }
    }
}

bool MaterialInstanceRegistration::NeedsFrames() const noexcept {
    for (const WeakPtr<MaterialInstanceWindow>& weak : windows_) {
        const SharedPtr<MaterialInstanceWindow> window = weak.Lock();
        if (window && window->NeedsFrames()) {
            return true;
        }
    }

    return false;
}

SharedPtr<MaterialPreview>
MaterialInstanceRegistration::FindPreview(const EditorPreviewViewport* viewport) const noexcept {
    for (const WeakPtr<MaterialInstanceWindow>& weak : windows_) {
        const SharedPtr<MaterialInstanceWindow> window = weak.Lock();
        if (window && window->Preview() && window->Preview()->Viewport().Get() == viewport) {
            return window->Preview();
        }
    }

    return {};
}

Result<void> MaterialInstanceRegistration::SyncReferences(const AssetPreSaveArgs& args) noexcept {
    const Result<AssetId> parent = ReadMaterialInstanceParent(args.packages, args.object);
    if (parent && parent.Value().IsNull()) {
        return Result<void>::Success();
    }

    // 연 패키지는 열어 둔다(5.4절).
    uint64 opens = 0;
    EditorDependencyOpener opener(args.packages, opens);
    const auto nodes = material::MaterialNodeLibrary::Get().Current();
    if (!nodes) {
        return Result<void>::Failure(nodes.Error());
    }

    const MaterialCookGatherContext gather{.registry = &args.packages.Registry(),
                                           .access = args.packages.Access(),
                                           .opener = &opener,
                                           .nodes = nodes.Value().Get()};
    bool changed = false;
    return SyncMaterialInstanceReferences(gather, args.object, changed);
}

Result<AssetEditorContent>
MaterialInstanceRegistration::Make(const AssetEditorArgs& args) noexcept {
    using ContentResult = Result<AssetEditorContent>;
    NamePool* names = args.details.assets != nullptr
                          ? args.details.assets->Packages().Registry().Names()
                          : nullptr;
    const Result<const MaterialCookCatalog*> catalog = shell_->catalog.Execute(names);
    if (!catalog) {
        return ContentResult::Failure(catalog.Error());
    }

    // 붙이지 못한 까닭은 preferences가 남긴다. 값은 이 실행 동안만 남는다.
    if (args.preview.settings != nullptr) {
        (void)shell_->preferences.Attach(*args.preview.settings, platform::PhysicalFileSystem());
        if (shell_->platformChoice != nullptr) {
            (void)shell_->platformChoice->Attach(*args.preview.settings,
                                                 platform::PhysicalFileSystem());
        }
    }

    for (usize index = windows_.Size(); index > 0; --index) {
        if (!windows_[index - 1].Lock()) {
            (void)windows_.TryRemoveAt(index - 1);
        }
    }

    auto made = SharedPtr<MaterialInstanceWindow>::TryMake(allocator_, allocator_);
    if (!made) {
        return ContentResult::Failure(made.Error());
    }

    MaterialInstanceTargets targets = shell_->targets.IsBound()
                                          ? shell_->targets.Execute(args.hostProfile)
                                          : MaterialInstanceTargets{};
    // 콤보와 같은 길로 연다. 콤보는 창의 내용보다 오래 산다.
    MaterialHierarchyMenu* const hierarchy = hierarchy_.Get();
    const SharedPtr<MaterialInstanceWindow>& window = made.Value();
    if (auto built = window->Build({.editor = &args,
                                    .extensions = &shell_->extensions,
                                    .commandSet = commandSet_,
                                    .catalog = catalog.Value(),
                                    .preferences = &shell_->preferences,
                                    .platforms = Move(targets.platforms),
                                    .platformChoice = shell_->platformChoice,
                                    .target = targets.material,
                                    .openAsset = Delegate<void(TypeId, AssetId)>::CreateLambda(
                                        [hierarchy](TypeId type, AssetId asset) noexcept {
                                            hierarchy->Open(type, asset);
                                        }),
                                    .viewports = shell_->viewports,
                                    .openSettings = shell_->openSettings});
        !built) {
        return ContentResult::Failure(built.Error());
    }

    // 창 객체는 release가 쥔다(host가 release를 부른 뒤 놓는다).
    auto release = Delegate<void()>::TryCreateLambda(
        allocator_, [kept = window]() noexcept { kept->Release(); });
    Result<void> listed = release ? windows_.TryPushBack(WeakPtr<MaterialInstanceWindow>(window))
                                  : Result<void>::Failure(release.Error());
    if (!listed) {
        window->Release();
        return ContentResult::Failure(listed.Error());
    }

    AssetEditorContent content{.element = SharedPtr<ui::Element>(window->Docks()),
                               .commands = window->Commands(),
                               .docks = window->Docks(),
                               .release = Move(release.Value())};
    if (window->IsFunctionInstance()) {
        content.layoutVariant = FunctionInstanceLayoutVariant;
        ConnectApplying(window->Applying(), content);
    }

    return ContentResult::Success(Move(content));
}

bool MaterialInstanceRegistration::SelfCheck(ui::Element& content,
                                             const PanelSelfCheckContext& context) noexcept {
    for (const WeakPtr<MaterialInstanceWindow>& weak : windows_) {
        const SharedPtr<MaterialInstanceWindow> window = weak.Lock();
        if (window && window->Docks().Get() == &content) {
            return window->SelfCheck(context);
        }
    }

    Log::Error(LogEditorMaterial,
               "The material instance editor self check got content it did not make");
    return false;
}

bool MaterialInstanceRegistration::IsFunctionWindow(const MenuFillContext& context) const noexcept {
    const auto* editor = context.Find<AssetEditorMenuContext>();
    for (const WeakPtr<MaterialInstanceWindow>& weak : windows_) {
        const SharedPtr<MaterialInstanceWindow> window = weak.Lock();
        if (editor != nullptr && window && window->Docks().Get() == editor->docks) {
            return window->IsFunctionInstance();
        }
    }

    return false;
}

Result<AssetId> MaterialInstanceRegistration::Create(const AssetCreateArgs& args, AssetId parent,
                                                     TypeId type) noexcept {
    EditorAssetSession* session = shell_ ? shell_->extensions.AssetSession() : nullptr;
    AssetOperationReport report(allocator_);
    Result<AssetId> made =
        session != nullptr && session->IsOpen()
            ? CreateMaterialInstance(*session, {.path = args.path, .parent = parent, .type = type},
                                     report)
            : Result<AssetId>::Failure(ErrorCode::NotReady);
    if (!made) {
        Log::Error(LogEditorMaterial,
                   "The material instance '{Path}' could not be created ({Error}, {Diagnostic})",
                   args.path, ErrorCodeName(made.Error()),
                   AssetDiagnosticName(report.diagnostic.code));
        NotifyCreateFailed(made.Error());
    }

    return made;
}

void MaterialInstanceRegistration::NotifyCreateFailed(ErrorCode error) noexcept {
    if (!shell_ || shell_->notifications == nullptr) {
        return;
    }

    ui::NotificationInfo info(allocator_);
    info.text = Text(InstanceCreateFailedText);
    info.subText = Text::FromValue(ErrorCodeName(error));
    info.defaultState = ui::NotificationCompletionState::Fail;
    (void)shell_->notifications->AddShowLogLink(info);
    // 띄우지 못하면 Add가 원인을 남긴다.
    (void)shell_->notifications->Add(Move(info));
}

Text MaterialInstanceRegistration::FunctionMenuText(Span<const AssetId> parents) noexcept {
    EditorAssetSession* session = shell_ ? shell_->extensions.AssetSession() : nullptr;
    // 여럿이면 쓰임이 섞일 수 있다.
    if (session == nullptr || !session->IsOpen() || parents.Size() != 1) {
        return Text(FunctionInstanceCreateMenuText);
    }

    // 읽지 못한 에셋은 만들 때 알린다.
    const auto usage = ReadMaterialFunctionUsage(session->Packages(), parents[0]);
    if (usage && usage.Value()) {
        switch (*usage.Value()) {
        case material::MaterialFunctionUsage::Layer:
            return Text(LayerInstanceCreateMenuText);
        case material::MaterialFunctionUsage::LayerBlend:
            return Text(BlendInstanceCreateMenuText);
        case material::MaterialFunctionUsage::General:
            break;
        }
    }

    return Text(FunctionInstanceCreateMenuText);
}

Result<void> MaterialInstanceRegistration::FillAssetMenu(ui::MenuBuilder& menu,
                                                         const MenuFillContext& context,
                                                         TypeId type) noexcept {
    const AssetContextMenuContext* selected = context.Find<AssetContextMenuContext>();
    if (selected == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    // 메뉴는 고른 에셋을 다음 메뉴까지만 빌려 준다.
    auto assets = SharedPtr<Array<AssetId>>::TryMake(allocator_, allocator_);
    if (!assets) {
        return Result<void>::Failure(assets.Error());
    }

    if (auto copied = assets.Value()->TryAppend(selected->assets); !copied) {
        return copied;
    }

    const bool isFunction = type == ObjectTypeIdOf<MaterialFunctionInstance>();
    // 람다에 다 담기에는 커서 하나로 묶는다.
    struct Request {
        SharedPtr<Array<AssetId>> parents;
        TypeId type;
    };
    auto request = SharedPtr<Request>::TryMake(allocator_, Request{assets.Value(), type});
    if (!request) {
        return Result<void>::Failure(request.Error());
    }

    MaterialInstanceRegistration* self = this;
    menu.AddEntry(isFunction ? FunctionMenuText(selected->assets) : Text(InstanceCreateMenuText),
                  {.execute = Delegate<void()>::CreateLambda(
                       [self, asked = request.Value(), browsing = selected->browsing]() noexcept {
                           self->CreateFrom(asked->parents->View(), asked->type, browsing);
                       }),
                   .icon = InstanceKindIcon,
                   .toolTip = Text(isFunction ? FunctionInstanceCreateMenuToolTip
                                              : InstanceCreateMenuToolTip)});
    return Result<void>::Success();
}

void MaterialInstanceRegistration::CreateFrom(Span<const AssetId> parents, TypeId type,
                                              ShellAssetBrowsing* browsing) noexcept {
    EditorAssetSession* session = shell_ ? shell_->extensions.AssetSession() : nullptr;
    if (session == nullptr || !session->IsOpen()) {
        NotifyCreateFailed(ErrorCode::NotReady);
        return;
    }

    Array<AssetId> made(allocator_);
    String folder(allocator_);
    String name(allocator_);
    for (const AssetId parent : parents) {
        Result<void> done = SuggestMaterialInstancePath(*session, parent, folder, name);
        if (done && parents.Size() == 1 && browsing != nullptr) {
            MaterialInstanceRegistration* self = this;
            auto begun = browsing->BeginCreate(
                {.folder = folder.View(),
                 .name = name.View(),
                 .type = type,
                 .create = AssetCreator::CreateLambda(
                     [self, parent, type](const AssetCreateArgs& args) noexcept {
                         return self->Create(args, parent, type);
                     })});
            if (begun) {
                naming_ = Move(begun.Value());
            } else {
                done = Result<void>::Failure(begun.Error());
            }
        } else if (done) {
            done = folder.TryAppend("/");
            if (done) {
                done = folder.TryAppend(name.View());
            }

            // 실패는 Create가 알린다.
            const Result<AssetId> created = done ? Create({.path = folder.View()}, parent, type)
                                                 : Result<AssetId>::Failure(done.Error());
            if (created) {
                (void)made.TryPushBack(created.Value());
            }
        }

        if (!done) {
            Log::Error(LogEditorMaterial,
                       "A material instance of {Asset} could not be created ({Error})", parent,
                       ErrorCodeName(done.Error()));
            NotifyCreateFailed(done.Error());
        }
    }

    if (!made.IsEmpty() && browsing != nullptr) {
        (void)browsing->ShowAssets(made.View());
    }
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
