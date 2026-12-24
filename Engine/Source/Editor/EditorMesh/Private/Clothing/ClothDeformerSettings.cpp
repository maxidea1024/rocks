#include "ClothDeformerSettings.h"

#include "../EditorMeshLog.h"
#include "ClothingState.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Controls/NumericEntryBox.h>
#include <UiFramework/Controls/SpinBox.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral MultipleInfluencesText =
    Loc("MeshEditor.Clothing.Deformer.MultipleInfluences", "Use Multiple Influences");
constexpr TextLiteral MultipleInfluencesToolTipText =
    Loc("MeshEditor.Clothing.Deformer.MultipleInfluencesToolTip",
        "When enabled, use multiple triangles from the simulation mesh to deform the render "
        "section, instead of a single one.");
constexpr TextLiteral SearchRadiusText =
    Loc("MeshEditor.Clothing.Deformer.SearchRadius", "Search Radius");
constexpr TextLiteral SearchRadiusToolTipText =
    Loc("MeshEditor.Clothing.Deformer.SearchRadiusToolTip",
        "The search radius around the render section vertices to look for all the influencing "
        "simulation triangles.");
constexpr TextLiteral SmoothTransitionText =
    Loc("MeshEditor.Clothing.Deformer.SmoothTransition", "Smooth Transition");
constexpr TextLiteral SmoothTransitionToolTipText =
    Loc("MeshEditor.Clothing.Deformer.SmoothTransitionToolTip",
        "Whether to enable smooth transitions between kinematic and dynamic simulation triangles "
        "deforming the render section.");

// 이름 칸과 값 칸의 비율과 여백이다(UE SSplitter 0.3·0.7, 왼쪽 여백 16·12).
constexpr float DeformerNameShare = 0.3f;
constexpr float DeformerValueShare = 0.7f;
constexpr float DeformerNameInset = 16.0f;
constexpr float DeformerValueInset = 12.0f;
constexpr float DeformerRowGap = 2.0f;
constexpr double SearchRadiusSliderMax = 1000.0;

// 한 줄이다: [이름] [값]. 이름과 값에 같은 도움말을 단다.
Result<void> AddDeformerRow(ui::StackPanel& rows, Allocator& allocator,
                            const SharedPtr<ui::TextShaper>& shaper, const Text& name,
                            const Text& toolTip, const SharedPtr<ui::Element>& value) noexcept {
    auto line =
        SharedPtr<ui::StackPanel>::TryMake(allocator, allocator, ui::StackDirection::Horizontal);
    auto label = ui::MakePlainLabel(allocator, shaper, name, ui::NormalFontSize);
    if (!line || !label) {
        return Result<void>::Failure(!line ? line.Error() : label.Error());
    }

    label.Value()->SetClipping(ui::ElementClipping::OnDemand);
    auto made = ui::SetTextToolTip(*label.Value(), allocator, shaper, toolTip);
    if (made) {
        made = ui::SetTextToolTip(*value, allocator, shaper, toolTip);
    }

    if (made) {
        made = line.Value()->TryAddSlot(label.Value(), {.rule = ui::StackSizeRule::Fill,
                                                        .weight = DeformerNameShare,
                                                        .before = DeformerNameInset,
                                                        .alignment = ui::StackAlignment::Center});
    }

    if (made) {
        made = line.Value()->TryAddSlot(value, {.rule = ui::StackSizeRule::Fill,
                                                .weight = DeformerValueShare,
                                                .before = DeformerValueInset,
                                                .after = DeformerNameInset,
                                                .alignment = ui::StackAlignment::Center,
                                                .mainAlignment = ui::StackAlignment::Start});
    }

    if (!made) {
        return made;
    }

    return rows.TryAddSlot(line.Value(), {.before = DeformerRowGap, .after = DeformerRowGap});
}

} // namespace

ClothDeformerSettings::ClothDeformerSettings(Allocator& allocator,
                                             SharedPtr<ClothingState> state) noexcept
    : StackPanel(allocator, ui::StackDirection::Vertical), allocator_(allocator),
      state_(Move(state)) {
}

template <class Change>
void ClothDeformerSettings::Write(const Change& change) noexcept {
    const ClothSnapshot::Lod* lod = state_->SelectedLod();
    if (lod != nullptr && state_->CanEdit()) {
        ClothSnapshot::Deformer next = lod->deformer;
        change(next);
        (void)state_->Editing().SetDeformer(state_->ClothIndex(), state_->LodIndex(), next);
    }

    // 고치지 못했거나 값이 그대로면 칸을 되돌린다.
    Sync();
}

Result<void> ClothDeformerSettings::Initialize(const SharedPtr<ui::TextShaper>& shaper,
                                               const ui::Platform& platform) noexcept {
    if (multiple_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto multiple = SharedPtr<ui::CheckBox>::TryMake(allocator_, allocator_);
    auto radius = SharedPtr<ui::NumericEntryBox>::TryMake(allocator_, allocator_, shaper, platform);
    auto smooth = SharedPtr<ui::CheckBox>::TryMake(allocator_, allocator_);
    if (!multiple || !radius || !smooth) {
        return Result<void>::Failure(!multiple ? multiple.Error()
                                     : !radius ? radius.Error()
                                               : smooth.Error());
    }

    ui::NumericEntryBox& entry = *radius.Value();
    auto made = entry.Initialize(ui::NormalFontSize, true);
    if (made) {
        made = entry.SetNumericKind(ui::NumericKind::Float);
    }

    if (made) {
        made = entry.SetValueRange(0.0, {});
    }

    if (made) {
        made = entry.SetSliderRange(0.0, SearchRadiusSliderMax);
    }

    if (made) {
        made = AddDeformerRow(*this, allocator_, shaper, Text(MultipleInfluencesText),
                              Text(MultipleInfluencesToolTipText),
                              SharedPtr<ui::Element>(multiple.Value()));
    }

    if (made) {
        made =
            AddDeformerRow(*this, allocator_, shaper, Text(SearchRadiusText),
                           Text(SearchRadiusToolTipText), SharedPtr<ui::Element>(radius.Value()));
    }

    if (made) {
        made = AddDeformerRow(*this, allocator_, shaper, Text(SmoothTransitionText),
                              Text(SmoothTransitionToolTipText),
                              SharedPtr<ui::Element>(smooth.Value()));
    }

    if (!made) {
        return made;
    }

    multiple_ = multiple.Value();
    radius_ = radius.Value();
    smooth_ = smooth.Value();
    multiple_->SetOnChanged(
        Delegate<void(ui::CheckState)>::CreateLambda([this](ui::CheckState checked) noexcept {
            Write([checked](ClothSnapshot::Deformer& deformer) noexcept {
                deformer.useMultipleInfluences = checked == ui::CheckState::Checked;
            });
        }));
    // 끄는 동안은 칸 안의 값만 바뀌고 확정할 때 한 번 쓴다(실행 취소 하나).
    radius_->SetOnValueCommitted(Delegate<void(double, ui::SpinCommitReason)>::CreateLambda(
        [this](double value, ui::SpinCommitReason) noexcept {
            if (radiusCloth_ != state_->ClothIndex() || radiusLod_ != state_->LodIndex()) {
                Log::Warning(LogEditorMesh,
                             "The selected cloth changed while its search radius was "
                             "edited; the value was discarded");
                Sync();
                return;
            }

            Write([value](ClothSnapshot::Deformer& deformer) noexcept {
                deformer.skinningKernelRadius = static_cast<float>(value);
            });
        }));
    smooth_->SetOnChanged(
        Delegate<void(ui::CheckState)>::CreateLambda([this](ui::CheckState checked) noexcept {
            Write([checked](ClothSnapshot::Deformer& deformer) noexcept {
                deformer.smoothTransition = checked == ui::CheckState::Checked;
            });
        }));
    Sync();
    return Result<void>::Success();
}

void ClothDeformerSettings::Sync() noexcept {
    if (!multiple_) {
        return;
    }

    const ClothSnapshot::Lod* lod = state_->SelectedLod();
    const ClothSnapshot::Deformer shown =
        lod != nullptr ? lod->deformer : ClothSnapshot::Deformer{};
    const bool editable = lod != nullptr && state_->CanEdit();
    if (const ui::SpinBox* spin = radius_->Spin(); spin == nullptr || !spin->IsEditing()) {
        radiusCloth_ = state_->ClothIndex();
        radiusLod_ = state_->LodIndex();
    }

    const auto checkState = [](bool on) noexcept {
        return on ? ui::CheckState::Checked : ui::CheckState::Unchecked;
    };
    auto set = multiple_->SetState(checkState(shown.useMultipleInfluences));
    if (set) {
        set = radius_->SetValue(static_cast<double>(shown.skinningKernelRadius));
    }

    if (set) {
        set = smooth_->SetState(checkState(shown.smoothTransition));
    }

    if (!set) {
        Log::Warning(LogEditorMesh, "The mesh proxy deformer settings could not be shown: {Error}",
                     ErrorCodeName(set.Error()));
    }

    multiple_->SetEnabled(editable);
    radius_->SetEnabled(editable && shown.useMultipleInfluences);
    smooth_->SetEnabled(editable);
}

ui::CheckBox* ClothDeformerSettings::MultipleInfluences() const noexcept {
    return multiple_.Get();
}

ui::NumericEntryBox* ClothDeformerSettings::SearchRadius() const noexcept {
    return radius_.Get();
}

ui::CheckBox* ClothDeformerSettings::SmoothTransition() const noexcept {
    return smooth_.Get();
}

} // namespace rocks::editor
