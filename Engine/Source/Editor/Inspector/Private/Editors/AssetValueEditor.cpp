#include "DefaultValueEditors.h"
#include "InspectorAssetCombo.h"
#include "InspectorAssetMenu.h"

#include <ToolElements/PropertyGrid/PropertyGridItem.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/HorizontalStack.h>

// 에셋 참조 값 칸이다(Docs/Design/RocksStrata 29장 ST6b3d 세부 5·6, 33.13절 5 — UE
// SPropertyEditorAsset의 에셋 모양: 메뉴 콤보(SPropertyMenuAssetPicker), Use Selected Asset, Browse
// to Asset). AssetId·Soft 값과 에셋 문서의 객체 참조(고르면 그 에셋을 열어 대표 객체 handle을
// 쓴다)가 같은 모양이다.
namespace rocks::editor {

namespace {

// UE 문구다(PropertyCustomizationHelpers.cpp "Use Selected Asset from the Content Browser"·"Browse
// to Asset in Content Browser" — Rocks 패널 이름 Asset Browser).
constexpr TextLiteral UseSelectedAssetToolTip =
    Loc("Inspector.Reference.UseSelectedAsset", "Use Selected Asset from the Asset Browser");
constexpr TextLiteral BrowseToAssetToolTip =
    Loc("Inspector.Reference.BrowseToAsset", "Browse to Asset in the Asset Browser");

// 에셋 칸 줄의 자식 순서다(콤보, Use Selected, 찾아가기 — 지어진 뒤 바뀌지 않는다).
constexpr usize AssetComboChild = 0;
constexpr usize AssetBrowseChild = 2;

// 에셋 칸을 만든다(메뉴 콤보 + Use Selected + 찾아가기 — 읽기 전용이면 콤보·Use Selected를 끄고
// 찾아가기는 둔다, UE와 같다). 다시 보이기는 콤보 글과 찾아가기 켜짐을 맞춘다.
Result<InspectorValueCell> MakeAssetCell(const InspectorValueArgs& args) noexcept {
    auto state = SharedPtr<InspectorAssetMenu>::TryMake(args.allocator, args.allocator, args.handle,
                                                        args.ui.platform, args.item.readOnly);
    auto row = SharedPtr<ui::HorizontalStack>::TryMake(args.allocator, args.allocator);
    if (!state || !row) {
        return Result<InspectorValueCell>::Failure(!state ? state.Error() : row.Error());
    }

    auto combo = SharedPtr<InspectorAssetCombo>::TryMake(
        args.allocator, args.allocator, state.Value(), args.ui.shaper, args.ui.fontSize);
    if (!combo) {
        return Result<InspectorValueCell>::Failure(combo.Error());
    }

    if (auto ready = combo.Value()->Initialize(); !ready) {
        return Result<InspectorValueCell>::Failure(ready.Error());
    }

    const SharedPtr<InspectorAssetMenu> shared = state.Value();
    auto use = MakeValueIconButton(
        args, ui::icons::Use, Text(UseSelectedAssetToolTip),
        Delegate<void()>::CreateLambda([shared]() noexcept { shared->UseSelected(); }));
    auto browse = MakeValueIconButton(
        args, ui::icons::BrowseContent, Text(BrowseToAssetToolTip),
        Delegate<void()>::CreateLambda([shared]() noexcept { shared->Browse(); }));
    if (!use || !browse) {
        return Result<InspectorValueCell>::Failure(!use ? use.Error() : browse.Error());
    }

    combo.Value()->SetEnabled(!args.item.readOnly);
    use.Value()->SetEnabled(!args.item.readOnly);
    browse.Value()->SetEnabled(shared->CanBrowse());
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
        return Result<InspectorValueCell>::Failure(built.Error());
    }

    const auto sync = [](ui::Element& element, const InspectorValueArgs&) noexcept {
        auto* shown = ui::ElementCast<ui::HorizontalStack>(&element);
        if (shown == nullptr || shown->ChildCount() <= AssetBrowseChild) {
            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }

        auto* picker = ui::ElementCast<InspectorAssetCombo>(shown->ChildAt(AssetComboChild));
        if (picker == nullptr || !picker->Menu()) {
            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }

        shown->ChildAt(AssetBrowseChild)->SetEnabled(picker->Menu()->CanBrowse());
        return picker->Refresh();
    };
    return Result<InspectorValueCell>::Success(
        InspectorValueCell{.element = row.Value(), .sync = InspectorValueSync::CreateLambda(sync)});
}

} // namespace

Result<InspectorValueCell> MakeAssetValue(const InspectorValueArgs& args) noexcept {
    return MakeAssetCell(args);
}

Result<InspectorValueCell> MakeAssetObjectValue(const InspectorValueArgs& args) noexcept {
    return MakeAssetCell(args);
}

} // namespace rocks::editor
