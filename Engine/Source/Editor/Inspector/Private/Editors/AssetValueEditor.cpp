#include "DefaultValueEditors.h"
#include "InspectorAssetCombo.h"
#include "InspectorAssetLine.h"
#include "InspectorAssetMenu.h"

#include <ToolElements/PropertyGrid/PropertyGridItem.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/HorizontalStack.h>

// 에셋 참조 값 칸이다(Docs/Design/RocksStrata 29장 ST6b3d 세부 5·6, 33.13절 5 — UE
// SPropertyEditorAsset의 에셋 모양: 메뉴 콤보(SPropertyMenuAssetPicker), Use Selected Asset, Browse
// to Asset). AssetId·Soft 값과 에셋 문서의 객체 참조(고르면 그 에셋을 열어 대표 객체 handle을
// 쓴다)가 같은 모양이다. 줄은 공개 에셋 칸(29장 ST6d5)과 같이 쓴다.
namespace rocks::editor {

namespace {

// UE 문구다(PropertyCustomizationHelpers.cpp "Use Selected Asset from the Content Browser"·"Browse
// to Asset in Content Browser" — Rocks 패널 이름 Asset Browser).
constexpr TextLiteral UseSelectedAssetToolTip =
    Loc("Inspector.Reference.UseSelectedAsset", "Use Selected Asset from the Asset Browser");
constexpr TextLiteral BrowseToAssetToolTip =
    Loc("Inspector.Reference.BrowseToAsset", "Browse to Asset in the Asset Browser");

// 필드 행 에셋 칸이다(줄 하나 — 다시 보이기는 줄 맞추기).
Result<InspectorValueCell> MakeAssetCell(const InspectorValueArgs& args) noexcept {
    auto menu = InspectorAssetMenu::ForField(args.allocator, args.handle, args.ui.platform,
                                             args.item.readOnly);
    if (!menu) {
        return Result<InspectorValueCell>::Failure(menu.Error());
    }

    auto line =
        MakeInspectorAssetLine(args.allocator, menu.Value(), args.ui.shaper, args.ui.fontSize);
    if (!line) {
        return Result<InspectorValueCell>::Failure(line.Error());
    }

    const auto sync = [](ui::Element& element, const InspectorValueArgs&) noexcept {
        auto* shown = ui::ElementCast<ui::HorizontalStack>(&element);
        if (shown == nullptr) {
            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }

        return SyncInspectorAssetLine(*shown);
    };
    return Result<InspectorValueCell>::Success(InspectorValueCell{
        .element = line.Value(), .sync = InspectorValueSync::CreateLambda(sync)});
}

} // namespace

Result<SharedPtr<ui::HorizontalStack>>
MakeInspectorAssetLine(Allocator& allocator, const SharedPtr<InspectorAssetMenu>& menu,
                       const SharedPtr<ui::TextShaper>& shaper, float fontSize) noexcept {
    if (!menu) {
        return Result<SharedPtr<ui::HorizontalStack>>::Failure(ErrorCode::InvalidArgument);
    }

    auto row = SharedPtr<ui::HorizontalStack>::TryMake(allocator, allocator);
    auto combo =
        SharedPtr<InspectorAssetCombo>::TryMake(allocator, allocator, menu, shaper, fontSize);
    if (!row || !combo) {
        return Result<SharedPtr<ui::HorizontalStack>>::Failure(!row ? row.Error() : combo.Error());
    }

    if (auto ready = combo.Value()->Initialize(); !ready) {
        return Result<SharedPtr<ui::HorizontalStack>>::Failure(ready.Error());
    }

    const SharedPtr<InspectorAssetMenu> shared = menu;
    auto use = MakeValueIconButton(
        allocator, shaper, ui::icons::Use, Text(UseSelectedAssetToolTip),
        Delegate<void()>::CreateLambda([shared]() noexcept { shared->UseSelected(); }));
    auto browse = MakeValueIconButton(
        allocator, shaper, ui::icons::BrowseContent, Text(BrowseToAssetToolTip),
        Delegate<void()>::CreateLambda([shared]() noexcept { shared->Browse(); }));
    if (!use || !browse) {
        return Result<SharedPtr<ui::HorizontalStack>>::Failure(!use ? use.Error() : browse.Error());
    }

    combo.Value()->SetEnabled(!menu->IsReadOnly());
    use.Value()->SetEnabled(!menu->IsReadOnly());
    browse.Value()->SetEnabled(menu->CanBrowse());
    ui::HorizontalStack& line = *row.Value();
    auto built = line.TryAddChild(combo.Value());
    if (built) {
        built = line.SetSlotLayout(*combo.Value(), ui::StackSlot{.rule = ui::StackSizeRule::Fill});
    }

    if (built) {
        built = line.TryAddChild(use.Value());
    }

    if (built) {
        built = line.SetSlotBefore(*use.Value(), InspectorValueButtonGap);
    }

    if (built) {
        built = line.TryAddChild(browse.Value());
    }

    if (!built) {
        return Result<SharedPtr<ui::HorizontalStack>>::Failure(built.Error());
    }

    return Result<SharedPtr<ui::HorizontalStack>>::Success(row.Value());
}

Result<void> SyncInspectorAssetLine(ui::HorizontalStack& line) noexcept {
    if (line.ChildCount() <= InspectorAssetLineBrowse) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    auto* picker = ui::ElementCast<InspectorAssetCombo>(line.ChildAt(InspectorAssetLineCombo));
    if (picker == nullptr || !picker->Menu()) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    const InspectorAssetMenu& menu = *picker->Menu();
    picker->SetEnabled(!menu.IsReadOnly());
    line.ChildAt(InspectorAssetLineUse)->SetEnabled(!menu.IsReadOnly());
    line.ChildAt(InspectorAssetLineBrowse)->SetEnabled(menu.CanBrowse());
    return picker->Refresh();
}

Result<InspectorValueCell> MakeAssetValue(const InspectorValueArgs& args) noexcept {
    return MakeAssetCell(args);
}

Result<InspectorValueCell> MakeAssetObjectValue(const InspectorValueArgs& args) noexcept {
    return MakeAssetCell(args);
}

} // namespace rocks::editor
