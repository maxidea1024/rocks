#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MeshPreviewToolBar.h"

#include "../MeshDetailsLayout.h"
#include "../MeshEditorRegistration.h"
#include "../MeshEditorWindow.h"
#include "../Viewport/StaticMeshViewCommands.h"
#include "MeshPreviewState.h"

#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <EditorFramework/Menus/MenuFillContext.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Menus/MenuSectionDesc.h>
#include <EditorFramework/Menus/MenuSectionFill.h>
#include <EditorViewport/EditorPreviewViewport.h>
#include <EditorViewport/EditorViewportToolbar.h>
#include <Localization/Loc.h>
#include <ToolElements/ToolBars/ToolBarBuilder.h>
#include <UiCore/VectorImageKey.h>
#include <UiFramework/Menus/MenuBuilder.h>

// 메시 편집기 미리보기 툴바의 묶음이다: LOD 콤보(Docs/Design/MeshEditor 13.4절 3), 정적 메시는 그
// 뒤의 UV 콤보(16.6절 8)와 맨 앞의 gizmo 모드 단추(16.7절 2).
namespace rocks::editor {

namespace {

constexpr StringView MeshPreviewLodSection = "LOD";
constexpr StringView MeshPreviewTransformSection = "Transform";
constexpr ui::VectorImageKey MeshPreviewLodIcon = ui::VectorImageKey::FromPath("Viewport/Lod");

// UE ViewportToolbar.cpp CreatePreviewLODSelectionSubmenu와 LODMenuCommands의 글이다(겹친
// "the the"는 고쳤다).
constexpr TextLiteral MeshPreviewLodToolTip =
    Loc("MeshEditor.Preview.Lod.ToolTip", "Set the Level of Detail of the viewport.");
constexpr TextLiteral MeshPreviewLodHeading = Loc("MeshEditor.Preview.Lod.Heading", "Preview LODs");
constexpr TextLiteral MeshPreviewLodAutoText = Loc("MeshEditor.Preview.Lod.Auto", "LOD Auto");
constexpr TextLiteral MeshPreviewLodAutoToolTip =
    Loc("MeshEditor.Preview.Lod.AutoToolTip", "Automatically select the Level of Detail.");
constexpr TextLiteral MeshPreviewLodText = Loc("MeshEditor.Preview.Lod.Number", "LOD {Lod}");
constexpr TextLiteral MeshPreviewLodEntryToolTip =
    Loc("MeshEditor.Preview.Lod.NumberToolTip", "Sets the Level of Detail to {Lod}");

Text MeshPreviewLodLabel(int32 lod) noexcept {
    return lod == MeshPreviewState::AutoLod ? Text(MeshPreviewLodAutoText)
                                            : MeshPreviewLodText.Format({{"Lod", lod}});
}

Text MeshPreviewLodEntryTip(int32 lod) noexcept {
    return lod == MeshPreviewState::AutoLod ? Text(MeshPreviewLodAutoToolTip)
                                            : MeshPreviewLodEntryToolTip.Format({{"Lod", lod}});
}

// 자동과 메시의 LOD마다 하나씩이다. LOD 수는 메뉴를 열 때 읽는다.
Result<void> FillLodMenu(ui::MenuBuilder& menu, const WeakPtr<MeshEditorWindow>& weak) noexcept {
    const SharedPtr<MeshEditorWindow> window = weak.Lock();
    const MeshDetailsLayout* layout = window ? window->DetailsLayout() : nullptr;
    if (layout == nullptr) {
        // 창이 내용을 놓는 중이다.
        return Result<void>::Success();
    }

    menu.BeginSection(Text(MeshPreviewLodHeading));
    const int32 count = static_cast<int32>(layout->LodCount());
    for (int32 lod = MeshPreviewState::AutoLod; lod < count; ++lod) {
        menu.AddEntry(MeshPreviewLodLabel(lod),
                      {.execute = Delegate<void()>::CreateLambda([weak, lod]() noexcept {
                           // 메뉴가 열린 동안 LOD가 줄었으면 없는 LOD를 고르지 않는다.
                           const SharedPtr<MeshEditorWindow> now = weak.Lock();
                           const MeshDetailsLayout* live = now ? now->DetailsLayout() : nullptr;
                           if (live != nullptr && lod < static_cast<int32>(live->LodCount())) {
                               now->PreviewState().SetLod(lod);
                           }
                       }),
                       .canExecute = Delegate<bool()>::CreateLambda([weak]() noexcept {
                           const SharedPtr<MeshEditorWindow> now = weak.Lock();
                           return now && now->PreviewState().CanChangeLod();
                       }),
                       .isChecked = Delegate<bool()>::CreateLambda([weak, lod]() noexcept {
                           const SharedPtr<MeshEditorWindow> now = weak.Lock();
                           return now && now->PreviewState().Lod() == lod;
                       }),
                       .check = ui::MenuCheckKind::Radio,
                       .toolTip = MeshPreviewLodEntryTip(lod)});
    }

    return Result<void>::Success();
}

Result<void> FillLodSection(ui::ToolBarBuilder& bar, const MenuFillContext& fill,
                            const MeshEditorRegistration& windows) noexcept {
    const auto* context = fill.Find<EditorPreviewViewportContext>();
    const SharedPtr<MeshEditorWindow> window =
        windows.FindWindow(context != nullptr ? context->viewport : nullptr);
    if (!window || window->DetailsLayout() == nullptr) {
        // 다른 에셋 편집기의 미리보기거나 내용을 놓은 창이다.
        return Result<void>::Success();
    }

    // UE는 View 묶음에 잇는다(구분선 없음).
    bar.BeginSection(MeshPreviewLodSection, false);
    bar.AddComboButton(
        MeshPreviewLodLabel(window->PreviewState().Lod()), MeshPreviewLodIcon,
        ui::MenuFill::CreateLambda([weak = WeakPtr<MeshEditorWindow>(window)](
                                       ui::MenuBuilder& menu) noexcept -> Result<void> {
            return FillLodMenu(menu, weak);
        }),
        Text(MeshPreviewLodToolTip));
    if (window->ViewTool() != nullptr) {
        AddStaticMeshUvCombo(bar, window);
    }

    return Result<void>::Success();
}

// gizmo가 있는 창에만 있다.
Result<void> FillTransformSection(ui::ToolBarBuilder& bar, const MenuFillContext& fill,
                                  const MeshEditorRegistration& windows) noexcept {
    const auto* context = fill.Find<EditorPreviewViewportContext>();
    EditorPreviewViewport* const viewport = context != nullptr ? context->viewport : nullptr;
    const SharedPtr<MeshEditorWindow> window = windows.FindWindow(viewport);
    if (!window || window->ViewTool() == nullptr || viewport->Commands() == nullptr) {
        return Result<void>::Success();
    }

    bar.BeginSection(MeshPreviewTransformSection, false);
    AppendEditorViewportTransform(bar, window->GetAllocator(), viewport->ToolbarTarget());
    AppendEditorViewportSnapping(bar, window->GetAllocator(), viewport->ToolbarTarget());
    return Result<void>::Success();
}

} // namespace

Result<void> RegisterMeshPreviewToolBar(MenuRegistry& menus, const MenuOwnerToken& owner,
                                        const MeshEditorRegistration& windows) noexcept {
    const MeshEditorRegistration* finder = &windows;
    if (auto added = menus.AddDynamicSection(
            owner, EditorPreviewToolbarMenuName,
            {.name = MeshPreviewTransformSection,
             .insert = {.position = MenuInsertPosition::Before,
                        .target = EditorPreviewToolbarViewSection}},
            {.toolBar = ToolBarDynamicFill::CreateLambda(
                 [finder](ui::ToolBarBuilder& bar, const MenuFillContext& fill) noexcept {
                     return FillTransformSection(bar, fill, *finder);
                 })});
        !added) {
        return added;
    }

    return menus.AddDynamicSection(
        owner, EditorPreviewToolbarMenuName,
        {.name = MeshPreviewLodSection,
         .insert = {.position = MenuInsertPosition::After,
                    .target = EditorPreviewToolbarViewSection}},
        {.toolBar = ToolBarDynamicFill::CreateLambda(
             [finder](ui::ToolBarBuilder& bar, const MenuFillContext& fill) noexcept {
                 return FillLodSection(bar, fill, *finder);
             })});
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
