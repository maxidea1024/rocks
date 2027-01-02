#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialPreviewToolBar.h"

#include "MaterialPreview.h"
#include "MaterialPreviewSlots.h"

#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Math/Vector2.h>
#include <Core/Move.h>
#include <EditorFramework/Shell/AssetPickerConfig.h>
#include <EditorFramework/Shell/ShellAssetBrowsing.h>
#include <EditorViewport/EditorPreviewViewport.h>
#include <Localization/Loc.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Object/NativeClass.h>
#include <ToolElements/ToolBars/ToolBarBuilder.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Menus/MenuBuilder.h>

// 머티리얼 미리보기의 도형 콤보다(Docs/Design/MaterialEditor 6.3절 6).
namespace rocks::editor {

namespace {

constexpr TextLiteral MaterialPreviewMeshHeading =
    Loc("MaterialEditor.Preview.MeshOptions", "Preview Mesh Options");
constexpr TextLiteral MaterialPreviewMeshMenuLabel =
    Loc("MaterialEditor.Preview.MeshMenu", "Preview Mesh");
constexpr TextLiteral MaterialPreviewMeshToolTip =
    Loc("MaterialEditor.Preview.MeshToolTip", "Choose the mesh that shows the material");
constexpr TextLiteral MaterialPreviewChooseMeshLabel =
    Loc("MaterialEditor.Preview.ChooseMesh", "Mesh...");
constexpr TextLiteral MaterialPreviewChooseMeshToolTip = Loc(
    "MaterialEditor.Preview.ChooseMeshToolTip", "Show the material on a static or skeletal mesh");
constexpr TextLiteral MaterialPreviewSlotsLabel =
    Loc("MaterialEditor.Preview.Slots", "Material Slots");
constexpr TextLiteral MaterialPreviewSlotsToolTip = Loc(
    "MaterialEditor.Preview.SlotsToolTip", "Mesh material slots to use when previewing material");
// 메뉴 안 에셋 선택기의 크기다(Inspector 에셋 칸의 선택기와 같다).
constexpr Vec2 MaterialPreviewPickerSize{300.0f, 300.0f};

using PreviewRef = WeakPtr<MaterialPreview>;

ui::MenuAction ShapeAction(const PreviewRef& preview,
                           const MaterialPreviewShapeInfo& row) noexcept {
    const MaterialPreviewShape shape = row.shape;
    ui::MenuAction action;
    action.check = ui::MenuCheckKind::Radio;
    action.icon = row.icon;
    action.isChecked = Delegate<bool()>::CreateLambda([preview, shape]() noexcept {
        const SharedPtr<MaterialPreview> shown = preview.Lock();
        return shown && shown->Choice().shape == shape;
    });
    if (shape != MaterialPreviewShape::Mesh) {
        action.execute = Delegate<void()>::CreateLambda([preview, shape]() noexcept {
            if (const SharedPtr<MaterialPreview> shown = preview.Lock()) {
                shown->Choose({.shape = shape});
            }
        });
    }

    return action;
}

// 메시 선택기를 넣는다. 고르면 도형을 바꾸고 메뉴를 모두 닫는다.
Result<void> FillMeshPicker(ui::MenuBuilder& menu, Allocator& allocator,
                            const PreviewRef& preview) noexcept {
    const SharedPtr<MaterialPreview> shown = preview.Lock();
    ShellAssetBrowsing* browsing = shown ? shown->Browsing() : nullptr;
    if (browsing == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const TypeId types[] = {ObjectTypeIdOf<StaticMesh>(), ObjectTypeIdOf<SkeletalMesh>()};
    const auto choose = [preview](Span<const AssetId> ids) noexcept {
        const SharedPtr<MaterialPreview> target = preview.Lock();
        if (!target || ids.IsEmpty() || !target->Viewport()) {
            return;
        }

        target->Choose({.shape = MaterialPreviewShape::Mesh, .mesh = ids[0]});
        if (ui::Application* app = ui::Application::Find(*target->Viewport())) {
            app->DismissPopups();
        }
    };
    auto picker =
        browsing->MakeAssetPicker({.types = types,
                                   .selection = AssetPickerSelectionMode::Single,
                                   .view = AssetPickerViewMode::List,
                                   .initialSelection = shown->Choice().mesh,
                                   .onSelected = AssetPickerCallback::CreateLambda(choose),
                                   .onConfirmed = AssetPickerCallback::CreateLambda(choose)});
    if (!picker) {
        return Result<void>::Failure(picker.Error());
    }

    auto box = SharedPtr<ui::SizeBox>::TryMake(allocator, allocator);
    if (!box) {
        return Result<void>::Failure(box.Error());
    }

    Result<void> built = box.Value()->TryAddChild(picker.Value());
    if (built) {
        built = box.Value()->SetWidthOverride(MaterialPreviewPickerSize.x);
    }

    if (built) {
        built = box.Value()->SetHeightOverride(MaterialPreviewPickerSize.y);
    }

    if (built) {
        menu.AddWidget(Text(), SharedPtr<ui::Element>(box.Value()));
    }

    return built;
}

} // namespace

Result<void> FillMaterialPreviewMenu(ui::MenuBuilder& menu, Allocator& allocator,
                                     const SharedPtr<MaterialPreview>& preview) noexcept {
    const PreviewRef weak(preview);
    menu.BeginSection(Text(MaterialPreviewMeshHeading));
    for (const MaterialPreviewShapeInfo& row : MaterialPreviewShapes()) {
        if (row.shape != MaterialPreviewShape::Mesh) {
            menu.AddEntry(Text(row.label), ShapeAction(weak, row));
            continue;
        }

        ShellAssetBrowsing* browsing = preview->Browsing();
        ui::MenuAction action = ShapeAction(weak, row);
        action.toolTip = Text(MaterialPreviewChooseMeshToolTip);
        const bool canPick = browsing != nullptr && browsing->CanMakeAssetPicker();
        action.canExecute =
            Delegate<bool()>::CreateLambda([canPick]() noexcept { return canPick; });
        Allocator* memory = &allocator;
        menu.AddSeparator();
        menu.AddSubMenu(Text(MaterialPreviewChooseMeshLabel),
                        ui::MenuFill::CreateLambda([memory, weak](ui::MenuBuilder& sub) noexcept {
                            return FillMeshPicker(sub, *memory, weak);
                        }),
                        Move(action));
    }

    ui::MenuAction slots;
    slots.toolTip = Text(MaterialPreviewSlotsToolTip);
    slots.canExecute = Delegate<bool()>::CreateLambda([weak]() noexcept {
        const SharedPtr<MaterialPreview> shown = weak.Lock();
        return shown && shown->SlotCount() != 0;
    });
    Allocator* memory = &allocator;
    menu.AddSubMenu(Text(MaterialPreviewSlotsLabel),
                    ui::MenuFill::CreateLambda([memory, weak](ui::MenuBuilder& sub) noexcept {
                        const SharedPtr<MaterialPreview> shown = weak.Lock();
                        if (!shown) {
                            return Result<void>::Failure(ErrorCode::NotReady);
                        }

                        Array<MaterialPreviewSlot> read(*memory);
                        if (auto found = shown->ReadSlots(read); !found) {
                            return found;
                        }

                        return FillMaterialPreviewSlotMenu(sub, *memory, shown, read.View());
                    }),
                    Move(slots));
    return Result<void>::Success();
}

Result<void> AppendMaterialPreviewToolBar(ui::ToolBarBuilder& bar, Allocator& allocator,
                                          const SharedPtr<MaterialPreview>& preview) noexcept {
    if (!preview) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const PreviewRef weak(preview);
    Allocator* memory = &allocator;
    bar.BeginSection(MaterialPreviewMeshSection, false);
    bar.AddIconComboButton(
        Text(MaterialPreviewMeshMenuLabel),
        MaterialPreviewShapeInfoOf(preview->Choice().shape).icon,
        ui::MenuFill::CreateLambda([memory, weak](ui::MenuBuilder& menu) noexcept {
            const SharedPtr<MaterialPreview> shown = weak.Lock();
            return shown ? FillMaterialPreviewMenu(menu, *memory, shown)
                         : Result<void>::Failure(ErrorCode::NotReady);
        }),
        Text(MaterialPreviewMeshToolTip));
    return Result<void>::Success();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
