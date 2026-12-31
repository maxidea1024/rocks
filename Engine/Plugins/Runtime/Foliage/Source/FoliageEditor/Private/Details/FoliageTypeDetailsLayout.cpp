#include "FoliageTypeDetailsLayout.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "FoliageReapplyField.h"
#include "FoliageTypeEditing.h"

#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Move.h>
#include <Core/Text/StringView.h>
#include <Localization/Loc.h>
#include <UiFramework/Controls/CheckState.h>

namespace rocks {

namespace {

constexpr StringView FoliageCategories[] = {
    "Mesh",        "Actor",          "Painting", "Placement", "Instance Settings",
    "Scalability", "Virtual Texture"};
// 다시 적용하는 것이 없는 묶음이다.
constexpr StringView FoliageStaticCategories[] = {"Mesh", "Actor", "Instance Settings",
                                                  "Scalability", "Virtual Texture"};
constexpr TextLiteral ReapplyCheckToolTip =
    Loc("Foliage.Details.ReapplyToolTip", "Whether the Reapply tool applies this setting again");

} // namespace

Result<void> FoliageTypeDetailsLayout::Customize(editor::InspectorLayoutBuilder& layout) noexcept {
    refresh_ = layout.RefreshRequest();
    auto shown = layout.SortCategories(FoliageCategories);
    if (shown) {
        // 상자가 대신한다.
        shown = layout.HideCategory("Reapply");
    }

    if (!shown) {
        return shown;
    }

    return isReapplying_ ? ShowReapplyFields(layout) : layout.HideField("densityAdjustmentFactor");
}

Result<void>
FoliageTypeDetailsLayout::ShowReapplyFields(editor::InspectorLayoutBuilder& layout) noexcept {
    auto shown = Result<void>::Success();
    for (const StringView category : FoliageStaticCategories) {
        shown = shown ? layout.HideCategory(category) : Move(shown);
    }

    for (const StringView field : FoliagePaintOnlyFields()) {
        shown = shown ? layout.HideField(field) : Move(shown);
    }

    for (const FoliageReapplyField& each : FoliageReapplyFields()) {
        if (!shown) {
            return shown;
        }

        // 표는 모듈의 상수라 가리켜도 된다.
        const FoliageReapplyField* const entry = &each;
        if (each.needsScaling && !showsScales_) {
            shown = layout.HideField(each.field);
        } else if (each.hasCheck) {
            editor::InspectorFieldToggle toggle;
            toggle.state = Delegate<ui::CheckState()>::CreateLambda(
                [this, entry]() noexcept { return editing_.FlagState(entry->flag); });
            toggle.change = Delegate<void(bool)>::CreateLambda([this, entry](bool isOn) noexcept {
                editing_.SetFlag(entry->flagName, isOn, "Edit Reapply Settings");
            });
            toggle.toolTip = Text(ReapplyCheckToolTip);
            shown = layout.SetFieldToggle(each.field, Move(toggle));
        } else {
            editor::InspectorFieldEdit edit;
            edit.enabled = Delegate<bool()>::CreateLambda([this, entry]() noexcept {
                return editing_.FlagState(entry->flag) != ui::CheckState::Unchecked;
            });
            shown = layout.EditField(each.field, Move(edit));
        }
    }

    return shown;
}

void FoliageTypeDetailsLayout::Update(bool isReapplying) noexcept {
    const bool showsScales =
        isReapplying && editing_.IsStarted() &&
        editing_.FlagState(&FoliageType::reapplyScaling) != ui::CheckState::Unchecked;
    if (isReapplying == isReapplying_ && showsScales == showsScales_) {
        return;
    }

    isReapplying_ = isReapplying;
    showsScales_ = showsScales;
    refresh_.Request();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
