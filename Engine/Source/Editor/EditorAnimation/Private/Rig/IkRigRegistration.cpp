#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "IkRigRegistration.h"

#include "../EditorAnimationLog.h"
#include "../Preview/AnimationPreview.h"
#include "../Preview/AnimationPreviewPanel.h"
#include "../Preview/AnimationSkeletonPreferences.h"
#include "IkRigCommands.h"
#include "IkRigCreate.h"
#include "IkRigSelfCheck.h"
#include "IkRigWindow.h"
#include "Preview/IkRigPreview.h"

#include <Core/Delegate.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorAnimation/IkRigEditorIds.h>
#include <EditorFramework/Commands/GenericCommandIds.h>
#include <EditorFramework/Menus/MenuFillContext.h>
#include <EditorFramework/Shell/AssetCategory.h>
#include <EditorFramework/Shell/AssetContextMenuContext.h>
#include <EditorFramework/Shell/AssetEditorMenuContext.h>
#include <EditorFramework/Shell/AssetEditorSampleArgs.h>
#include <EditorViewport/EditorPreviewViewport.h>
#include <IkRig/IkRig.generated.h>
#include <IkRig/IkRig.h>
#include <Localization/Loc.h>
#include <Object/NativeClass.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiCore/ThemeColors.h>
#include <UiCore/VectorImageKey.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Menus/MenuBuilder.h>

namespace rocks::editor {

namespace ik_rig_registration {

constexpr TextLiteral EditorText = Loc("IkRigEditor.Name", "IK Rig Editor");
constexpr TextLiteral KindText = Loc("AssetKind.IkRig", "IK Rig");
constexpr TextLiteral CreateSectionText = Loc("AssetKind.CreateSection.Retargeting", "Retargeting");
constexpr TextLiteral MeshMenuHeading = Loc("IkRigEditor.MeshMenu.Heading", "Create");
constexpr TextLiteral MeshMenuToolTip =
    Loc("IkRigEditor.MeshMenu.CreateToolTip", "Creates an IK rig for each selected mesh.");
constexpr StringView MeshMenuName = "AssetBrowser.AssetContextMenu.SkeletalMesh";
constexpr StringView MeshMenuSection = "IkRig";
constexpr StringView MenuOwnerName = "EditorAnimation.IkRigEditor";
constexpr StringView LodSection = "IkRigPreview";
constexpr ui::VectorImageKey KindIcon = ui::VectorImageKey::FromPath("AssetBrowser/IkRig");
// 기본 배치를 바꾸면 올린다.
constexpr uint32 LayoutVersion = 4;

// 메뉴는 고른 에셋을 다음 메뉴까지만 빌려 준다. 명령이 떠서 쥔다.
struct CreateRequest {
    CreateRequest(const SkeletonAssetCreateServices& shell, ShellAssetBrowsing* shown) noexcept
        : services(shell), browsing(shown), meshes(shell.allocator) {
    }

    SkeletonAssetCreateServices services;
    ShellAssetBrowsing* browsing = nullptr;
    Array<AssetId> meshes;
};

Result<void> FillMeshMenu(const SkeletonAssetCreateServices& services, ui::MenuBuilder& menu,
                          const MenuFillContext& context) noexcept {
    const auto* const selected = context.Find<AssetContextMenuContext>();
    if (selected == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    auto request =
        SharedPtr<CreateRequest>::TryMake(services.allocator, services, selected->browsing);
    if (!request) {
        return Result<void>::Failure(request.Error());
    }

    if (auto copied = request.Value()->meshes.TryAppend(selected->assets); !copied) {
        return copied;
    }

    menu.AddEntry(Text(KindText),
                  {.execute = Delegate<void()>::CreateLambda([asked = request.Value()]() noexcept {
                       CreateIkRigsFromMeshes(asked->services, asked->meshes.View(),
                                              asked->browsing);
                   }),
                   .icon = KindIcon,
                   .toolTip = Text(MeshMenuToolTip)});
    return Result<void>::Success();
}

} // namespace ik_rig_registration

IkRigRegistration::IkRigRegistration(Allocator& allocator) noexcept
    : allocator_(allocator), windows_(allocator) {
}

IkRigRegistration::~IkRigRegistration() noexcept {
    Release();
}

Result<void> IkRigRegistration::Register(const Shell& shell, const ModuleLease& lease) noexcept {
    if (extensions_ != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    extensions_ = &shell.extensions;
    platform_ = shell.platform;
    viewports_ = shell.viewports;
    skeletons_ = &shell.skeletons;
    Result<void> ready = RegisterKind(shell, lease);
    ready = ready ? RegisterCommands(shell.commands, lease) : Move(ready);
    ready = ready ? RegisterMenus(shell, lease) : Move(ready);
    ready = ready ? RegisterEditor(shell, lease) : Move(ready);
    if (!ready) {
        Log::Error(LogEditorAnimation, "The IK rig editor could not be registered ({Error})",
                   ErrorCodeName(ready.Error()));
        Release();
    }

    return ready;
}

void IkRigRegistration::Release() noexcept {
    editor_.Reset();
    menuOwner_.Reset();
    commandsToken_.Reset();
    if (commandSet_) {
        // 부모 셋은 셸의 것이다.
        (void)commandSet_->SetParent(nullptr);
    }

    creation_.Reset();
    kind_.Reset();
    windows_.Clear();
    skeletons_ = nullptr;
    viewports_ = nullptr;
    extensions_ = nullptr;
}

Result<void> IkRigRegistration::RegisterKind(const Shell& shell,
                                             const ModuleLease& lease) noexcept {
    using namespace ik_rig_registration;
    const TypeId type = ObjectTypeIdOf<IkRig>();
    auto kind = shell.kinds.Register({.type = type,
                                      .displayName = Text(KindText),
                                      .icon = KindIcon,
                                      .tint = ui::ThemeSlot::AccentYellow,
                                      .categories = AssetCategoryBit(AssetCategory::Animation),
                                      .lease = lease});
    if (!kind) {
        return Result<void>::Failure(kind.Error());
    }

    kind_ = Move(kind.Value());
    const SkeletonAssetCreateServices services{.allocator = allocator_,
                                               .extensions = shell.extensions,
                                               .notifications = shell.notifications};
    auto creation = shell.kinds.RegisterCreation(
        {.type = type,
         .displayName = Text(KindText),
         .defaultName = NewIkRigName,
         .icon = KindIcon,
         .categories = AssetCategoryBit(AssetCategory::Animation),
         .create = AssetCreator::CreateLambda([services](const AssetCreateArgs& args) noexcept {
             return CreateIkRig(services, args);
         }),
         .createSection = Text(CreateSectionText),
         .lease = lease});
    if (!creation) {
        return Result<void>::Failure(creation.Error());
    }

    creation_ = Move(creation.Value());
    return Result<void>::Success();
}

Result<void> IkRigRegistration::RegisterCommands(EditorCommands& commands,
                                                 const ModuleLease& lease) noexcept {
    if (!commandSet_) {
        auto made = SharedPtr<ui::CommandSet>::TryMake(allocator_, allocator_);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        if (auto defined = DefineIkRigCommands(*made.Value(), allocator_); !defined) {
            return defined;
        }

        commandSet_ = Move(made.Value());
    }

    // 부모는 단축키가 겹치는지 보는 범위다.
    const ui::CommandSet* const parent = commands.FindSet(GenericCommandSetName);
    if (parent == nullptr) {
        Log::Warning(LogEditorAnimation,
                     "The IK rig editor commands have no generic command set to check shortcut "
                     "clashes against");
    }

    if (auto parented = commandSet_->SetParent(parent); !parented) {
        return parented;
    }

    auto token = commands.RegisterSet(IkRigEditorCommandSetName, *commandSet_, lease);
    if (!token) {
        return Result<void>::Failure(token.Error());
    }

    commandsToken_ = Move(token.Value());
    return Result<void>::Success();
}

Result<void> IkRigRegistration::RegisterMenus(const Shell& shell,
                                              const ModuleLease& lease) noexcept {
    using namespace ik_rig_registration;
    auto owner = shell.menus.CreateOwner(MenuOwnerName, lease);
    if (!owner) {
        return Result<void>::Failure(owner.Error());
    }

    // 툴바 자체는 host가 창을 열 때 등록한다.
    menuOwner_ = Move(owner.Value());
    auto added = shell.menus.AddDynamicSection(
        menuOwner_, IkRigEditorToolBarName, {.name = IkRigSetupSection},
        {.toolBar = ToolBarDynamicFill::CreateLambda(
             [this](ui::ToolBarBuilder& bar, const MenuFillContext& context) noexcept {
                 return FillToolBar(bar, context);
             })});
    added = added ? RegisterAnimationPreviewLod(shell.menus, menuOwner_, LodSection, *this)
                  : Move(added);
    if (!added) {
        return added;
    }

    const SkeletonAssetCreateServices services{.allocator = allocator_,
                                               .extensions = shell.extensions,
                                               .notifications = shell.notifications};
    return shell.menus.AddDynamicSection(
        menuOwner_, MeshMenuName,
        {.name = MeshMenuSection,
         .heading = Text(MeshMenuHeading),
         .insert = {.position = MenuInsertPosition::Last}},
        {.menu = MenuDynamicFill::CreateLambda(
             [services](ui::MenuBuilder& menu, const MenuFillContext& context) noexcept {
                 return FillMeshMenu(services, menu, context);
             })});
}

Result<void> IkRigRegistration::RegisterEditor(const Shell& shell,
                                               const ModuleLease& lease) noexcept {
    using namespace ik_rig_registration;
    const SkeletonAssetCreateServices services{.allocator = allocator_,
                                               .extensions = shell.extensions,
                                               .notifications = shell.notifications};
    auto editor = extensions_->RegisterAssetEditor(
        ObjectTypeIdOf<IkRig>(),
        {.name = IkRigEditorName,
         .displayName = Text(EditorText),
         .make = AssetEditorFactory::CreateLambda(
             [this](const AssetEditorArgs& args) noexcept { return Make(args); }),
         .layoutVersion = LayoutVersion,
         .selfCheck = AssetEditorSelfCheck::CreateLambda(
             [this](ui::Element& content, const PanelSelfCheckContext& context) noexcept {
                 return SelfCheck(content, context);
             }),
         .makeSample = AssetEditorSampleMaker::CreateLambda(
             [services](const AssetEditorSampleArgs& args) noexcept {
                 return MakeIkRigSample(services, args);
             }),
         .lease = lease});
    if (!editor) {
        return Result<void>::Failure(editor.Error());
    }

    editor_ = Move(editor.Value());
    return Result<void>::Success();
}

Result<AssetEditorContent> IkRigRegistration::Make(const AssetEditorArgs& args) noexcept {
    using Made = Result<AssetEditorContent>;
    if (args.preview.settings != nullptr) {
        // 붙이지 못하면 까닭이 로그에 남고, 고른 것은 이번 실행에만 남는다.
        (void)skeletons_->Attach(*args.preview.settings, platform::PhysicalFileSystem());
    }

    auto made = SharedPtr<IkRigWindow>::TryMake(allocator_, allocator_);
    if (!made) {
        return Made::Failure(made.Error());
    }

    const SharedPtr<IkRigWindow>& window = made.Value();
    Result<void> built = window->Build({.editor = &args,
                                        .extensions = extensions_,
                                        .platform = platform_,
                                        .commandSet = commandSet_,
                                        .viewports = viewports_,
                                        .skeletons = skeletons_});
    built = built ? KeepWindow(window) : Move(built);
    // host가 release를 부른 뒤 놓으면 창 객체가 부서진다.
    auto release = Delegate<void()>::CreateLambda([window]() noexcept { window->Release(); });
    if (!built) {
        release.Execute();
        return Made::Failure(built.Error());
    }

    return Made::Success({.element = SharedPtr<ui::Element>(window->Docks()),
                          .commands = window->Commands(),
                          .docks = window->Docks(),
                          .toolBarEnd = window->ToolBarEnd(),
                          .release = Move(release)});
}

Result<void> IkRigRegistration::KeepWindow(const SharedPtr<IkRigWindow>& window) noexcept {
    // 놓인 창을 치운다.
    for (usize index = windows_.Size(); index > 0; --index) {
        if (!windows_[index - 1].Lock()) {
            (void)windows_.TryRemoveAt(index - 1);
        }
    }

    return windows_.TryPushBack(WeakPtr<IkRigWindow>(window));
}

SharedPtr<IkRigWindow> IkRigRegistration::FindWindow(const ui::Element* docks) const noexcept {
    for (const WeakPtr<IkRigWindow>& weak : windows_) {
        SharedPtr<IkRigWindow> window = weak.Lock();
        if (window && !window->IsReleased() && docks != nullptr &&
            static_cast<const ui::Element*>(window->Docks().Get()) == docks) {
            return window;
        }
    }

    return {};
}

AnimationPreviewWindow
IkRigRegistration::FindPreviewWindow(const ui::Element* docks) const noexcept {
    const SharedPtr<IkRigWindow> window = FindWindow(docks);
    return window && window->Preview() ? AnimationPreviewWindow{.panel = window->Preview()->Panel(),
                                                                .commands = window->Commands()}
                                       : AnimationPreviewWindow{};
}

SharedPtr<AnimationPreviewControl>
IkRigRegistration::FindPreview(const ui::Element* viewport) const noexcept {
    for (const WeakPtr<IkRigWindow>& weak : windows_) {
        const SharedPtr<IkRigWindow> window = weak.Lock();
        const AnimationPreview* const shown = window && !window->IsReleased() && window->Preview()
                                                  ? window->Preview()->Preview()
                                                  : nullptr;
        if (shown != nullptr && viewport != nullptr &&
            static_cast<const ui::Element*>(shown->Viewport().Get()) == viewport) {
            return SharedPtr<AnimationPreviewControl>(window->Preview());
        }
    }

    return {};
}

Result<void> IkRigRegistration::FillToolBar(ui::ToolBarBuilder& bar,
                                            const MenuFillContext& context) noexcept {
    const auto* const editor = context.Find<AssetEditorMenuContext>();
    const SharedPtr<IkRigWindow> window =
        editor != nullptr ? FindWindow(editor->docks) : SharedPtr<IkRigWindow>{};
    // 메뉴 편집기의 미리 보기에는 창이 없다.
    return window ? window->FillToolBar(bar) : Result<void>::Success();
}

bool IkRigRegistration::SelfCheck(ui::Element& content,
                                  const PanelSelfCheckContext& context) noexcept {
    if (const SharedPtr<IkRigWindow> window = FindWindow(&content)) {
        return window->SelfCheck(context);
    }

    Log::Error(LogEditorAnimation, "The IK rig editor self check got content it did not make");
    return false;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
