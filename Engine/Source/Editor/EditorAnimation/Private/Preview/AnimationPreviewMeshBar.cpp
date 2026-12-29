#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationPreviewMeshBar.h"

#include "AnimationPreviewMenus.h"
#include "AnimationPreviewPanel.h"

#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Math/Vector2.h>
#include <Core/Move.h>
#include <EditorFramework/Menus/MenuFillContext.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Menus/MenuSectionDesc.h>
#include <EditorFramework/Menus/MenuSectionFill.h>
#include <EditorFramework/Shell/AssetEditorMenuContext.h>
#include <EditorFramework/Shell/AssetPickerConfig.h>
#include <EditorFramework/Shell/ShellAssetBrowsing.h>
#include <EditorViewport/EditorPreviewViewport.h>
#include <Localization/Loc.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <Object/NativeClass.h>
#include <ToolElements/Docking/DockManager.h>
#include <ToolElements/ToolBars/ToolBarBuilder.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Menus/MenuBuilder.h>

namespace rocks::editor {

namespace animation_preview_mesh_bar {

using PanelRef = WeakPtr<AnimationPreviewPanel>;

constexpr TextLiteral PreviewMeshText = Loc("AnimationPreview.Mesh.Label", "Preview Mesh");
constexpr TextLiteral PreviewMeshToolTipText =
    Loc("AnimationPreview.Mesh.ToolTip",
        "Changes the preview mesh of this window. The asset keeps its own until you apply the "
        "change.");
constexpr TextLiteral ChooseMeshHeading =
    Loc("AnimationPreview.Mesh.ChooseHeading", "Choose Preview Mesh");
constexpr TextLiteral ApplyMeshText =
    Loc("AnimationPreview.Commands.ApplyPreviewMesh", "Apply to Asset");
constexpr TextLiteral ApplyMeshToolTipText =
    Loc("AnimationPreview.Commands.ApplyPreviewMeshToolTip",
        "Saves the current preview mesh in this asset. The mesh must be in a content folder that "
        "this asset can reference.");
constexpr ui::VectorImageKey MeshIcon = ui::VectorImageKey::FromPath("AssetBrowser/SkeletalMesh");
// 메뉴 안 에셋 선택기의 크기다(Inspector 에셋 칸의 선택기와 같다).
constexpr Vec2 PickerSize{300.0f, 300.0f};

// 고르면 메시를 바꾸고 메뉴를 닫는다. inMenu는 메뉴 안의 요소다.
void ChooseMesh(const PanelRef& weak, const WeakPtr<ui::SizeBox>& inMenu,
                Span<const AssetId> chosen) noexcept {
    const SharedPtr<AnimationPreviewPanel> panel = weak.Lock();
    if (!panel || chosen.IsEmpty()) {
        return;
    }

    panel->ChooseMesh(chosen[0]);
    const SharedPtr<ui::SizeBox> element = inMenu.Lock();
    if (ui::Application* const app = element ? ui::Application::Find(*element) : nullptr) {
        app->DismissPopups();
    }
}

Result<void> FillMeshMenu(ui::MenuBuilder& menu, const PanelRef& weak,
                          Allocator& allocator) noexcept {
    const SharedPtr<AnimationPreviewPanel> panel = weak.Lock();
    ShellAssetBrowsing* const browsing = panel ? panel->Browsing() : nullptr;
    if (browsing == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto box = SharedPtr<ui::SizeBox>::TryMake(allocator, allocator);
    if (!box) {
        return Result<void>::Failure(box.Error());
    }

    const TypeId types[] = {ObjectTypeIdOf<SkeletalMesh>()};
    const auto choose =
        [weak, inMenu = WeakPtr<ui::SizeBox>(box.Value())](Span<const AssetId> chosen) noexcept {
            ChooseMesh(weak, inMenu, chosen);
        };
    auto picker = browsing->MakeAssetPicker(
        {.types = types,
         .filter = AssetPickerFilter::CreateLambda([weak](AssetId mesh) noexcept {
             const SharedPtr<AnimationPreviewPanel> shown = weak.Lock();
             return shown && shown->Meshes().CanShow(mesh);
         }),
         .selection = AssetPickerSelectionMode::Single,
         .view = AssetPickerViewMode::List,
         .initialSelection = panel->Meshes().Shown(),
         .onSelected = AssetPickerCallback::CreateLambda(choose),
         .onConfirmed = AssetPickerCallback::CreateLambda(choose)});
    if (!picker) {
        return Result<void>::Failure(picker.Error());
    }

    Result<void> built = box.Value()->TryAddChild(picker.Value());
    if (built) {
        built = box.Value()->SetWidthOverride(PickerSize.x);
    }

    if (built) {
        built = box.Value()->SetHeightOverride(PickerSize.y);
    }

    if (built) {
        menu.BeginSection(Text(ChooseMeshHeading));
        menu.AddWidget(Text(), SharedPtr<ui::Element>(box.Value()));
    }

    return built;
}

bool CanChooseMesh(const PanelRef& weak) noexcept {
    const SharedPtr<AnimationPreviewPanel> panel = weak.Lock();
    const ShellAssetBrowsing* const browsing = panel ? panel->Browsing() : nullptr;
    return browsing != nullptr && browsing->CanMakeAssetPicker() && panel->CanChangeMesh() &&
           panel->Meshes().State() == AnimationPreviewMeshChoice::Chosen;
}

Result<void> FillSection(ui::ToolBarBuilder& bar, const MenuFillContext& fill,
                         const AnimationPreviewMeshBarDesc& desc,
                         const AnimationPreviewFinder& finder, Allocator& allocator) noexcept {
    const auto* const context = fill.Find<AssetEditorMenuContext>();
    const AnimationPreviewWindow window =
        finder.FindPreviewWindow(context != nullptr ? context->docks : nullptr);
    if (!window.panel || !window.commands) {
        // 내용을 놓은 창이다.
        return Result<void>::Success();
    }

    const PanelRef weak(window.panel);
    const StringView name = window.panel->MeshName();
    Allocator* const memory = &allocator;
    bar.BeginSection(desc.section);
    bar.AddComboButton(
        name.IsEmpty() ? Text(PreviewMeshText) : Text::FromValue(name), MeshIcon,
        ui::MenuFill::CreateLambda([weak, memory](ui::MenuBuilder& menu) noexcept {
            return FillMeshMenu(menu, weak, *memory);
        }),
        Text(PreviewMeshToolTipText),
        Delegate<bool()>::CreateLambda([weak]() noexcept { return CanChooseMesh(weak); }));
    bar.AddCommand(desc.applyCommand, *window.commands, ui::MenuCheckKind::None, ui::icons::Use);
    return Result<void>::Success();
}

} // namespace animation_preview_mesh_bar

Result<void> AddAnimationPreviewMeshBar(MenuRegistry& menus, const MenuOwnerToken& owner,
                                        const AnimationPreviewMeshBarDesc& desc,
                                        const AnimationPreviewFinder& finder,
                                        Allocator& allocator) noexcept {
    return menus.AddDynamicSection(
        owner, desc.toolBar, {.name = desc.section, .insert = desc.insert},
        {.toolBar = ToolBarDynamicFill::CreateLambda(
             [shown = &desc, windows = &finder,
              memory = &allocator](ui::ToolBarBuilder& bar, const MenuFillContext& fill) noexcept {
                 return animation_preview_mesh_bar::FillSection(bar, fill, *shown, *windows,
                                                                *memory);
             })});
}

Result<void> DefineAnimationPreviewMeshCommand(ui::CommandSet& set, Guid id,
                                               const Text& category) noexcept {
    using namespace animation_preview_mesh_bar;
    return set.Add(id, Text(ApplyMeshText), Text(ApplyMeshToolTipText), {}, category);
}

Result<void> MapAnimationPreviewMeshCommand(ui::CommandList& list, Guid id,
                                            const WeakPtr<AnimationPreviewPanel>& panel) noexcept {
    return list.Map(id, {.execute = Delegate<void()>::CreateLambda([weak = panel]() noexcept {
                             if (const SharedPtr<AnimationPreviewPanel> shown = weak.Lock()) {
                                 shown->ApplyMesh();
                             }
                         }),
                         .canExecute = Delegate<bool()>::CreateLambda([weak = panel]() noexcept {
                             const SharedPtr<AnimationPreviewPanel> shown = weak.Lock();
                             return shown && shown->CanApplyMesh();
                         })});
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
