#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SkinWeightTableRow.h"

#include "SkinWeightTable.h"

#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <Localization/Loc.h>
#include <MeshModelingTools/Tools/EditSkinWeightsActions.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/NumericEntryBox.h>
#include <UiFramework/Controls/SpinBox.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Lists/HeaderRow.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace skin_weight_table_row_file {

constexpr TextLiteral WeightToolTip = Loc("MeshTools.EditSkinWeights.BoneWeight.ToolTip",
                                          "Set the weight on this bone for the selected vertices.");
constexpr TextLiteral PruneToolTip = Loc("MeshTools.EditSkinWeights.PruneBone.ToolTip",
                                         "Prune the influence from the selected vertices.");
constexpr Vec2 PruneIconSize{16.0f, 16.0f};
constexpr float CellGap = 4.0f;
// 보이는 글의 마지막 자리보다 작은 차이다.
constexpr double ShownPrecision = 1.0e-6;

} // namespace skin_weight_table_row_file

using namespace skin_weight_table_row_file;

SkinWeightTableRow::SkinWeightTableRow(Allocator& allocator, const SkinWeightPanelLink& link,
                                       SharedPtr<ui::HeaderRow> header) noexcept
    : Element(allocator), allocator_(allocator), link_(link), header_(Move(header)) {
}

SkinWeightTableRow::~SkinWeightTableRow() noexcept = default;

Result<void> SkinWeightTableRow::Initialize(const InspectorRowUi& rowUi) noexcept {
    rowUi_ = rowUi;
    auto name = SharedPtr<ui::TextLabel>::TryMake(allocator_, allocator_);
    if (!name) {
        return Result<void>::Failure(name.Error());
    }

    name_ = Move(name.Value());
    name_->SetVisibility(ui::Visibility::HitTestInvisible);
    auto built = TryAddChild(name_);
    if (built) {
        built = ui::EnableEllipsis(*name_, allocator_, rowUi_.shaper, rowUi_.fontSize);
    }

    if (built) {
        built = BuildWeight();
    }

    return built ? BuildPrune() : Move(built);
}

Result<void> SkinWeightTableRow::BuildWeight() noexcept {
    auto weight = SharedPtr<ui::NumericEntryBox>::TryMake(allocator_, allocator_, rowUi_.shaper,
                                                          rowUi_.platform);
    if (!weight) {
        return Result<void>::Failure(weight.Error());
    }

    weight_ = Move(weight.Value());
    auto built = weight_->Initialize(rowUi_.fontSize, true);
    if (built) {
        built = weight_->SetNumericKind(ui::NumericKind::Float);
    }

    if (built) {
        built = weight_->SetValueRange(0.0, 1.0);
    }

    if (built) {
        built = weight_->SetSliderRange(0.0, 1.0);
    }

    if (built) {
        built = ui::SetTextToolTip(*weight_, allocator_, rowUi_.shaper, Text(WeightToolTip));
    }

    if (!built) {
        return built;
    }

    weight_->SetOnDragBegin(Delegate<void()>::CreateLambda([this]() noexcept { BeginSlide(); }));
    weight_->SetOnDragEnd(
        Delegate<void(double)>::CreateLambda([this](double) noexcept { EndSlide(); }));
    weight_->SetOnValueChanged(Delegate<void(double)>::CreateLambda([this](double value) noexcept {
        if (EditSkinWeightsActions* const actions = link_.Actions();
            sliding_ && actions != nullptr) {
            actions->Slide(static_cast<float>(value));
        }
    }));
    weight_->SetOnValueCommitted(Delegate<void(double, ui::SpinCommitReason)>::CreateLambda(
        [this](double value, ui::SpinCommitReason reason) noexcept {
            CommitWeight(value, reason);
        }));
    return TryAddChild(weight_);
}

Result<void> SkinWeightTableRow::BuildPrune() noexcept {
    auto icon = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    auto button = SharedPtr<ui::Button>::TryMake(allocator_, allocator_);
    if (!icon || !button) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    icon.Value()->SetDesiredSize(PruneIconSize);
    icon.Value()->SetVisibility(ui::Visibility::HitTestInvisible);
    prune_ = Move(button.Value());
    auto built = icon.Value()->SetStyleBrush(
        ui::StyleBrush::Svg(ui::icons::Delete, PruneIconSize, ui::ThemeSlot::Foreground));
    if (built) {
        built = prune_->Construct({.content = icon.Value(),
                                   .horizontalAlignment = ui::StackAlignment::Center,
                                   .verticalAlignment = ui::StackAlignment::Center,
                                   .onClicked = Delegate<void()>::CreateLambda([this]() noexcept {
                                       if (EditSkinWeightsActions* const actions = link_.Actions();
                                           actions != nullptr) {
                                           actions->PruneBone(bone_);
                                       }
                                   })});
    }

    if (built) {
        built = prune_->SetAccessibility(Text(PruneToolTip), {}, ui::AccessibleBehavior::Custom,
                                         ui::AccessibleBehavior::Auto, false);
    }

    if (built) {
        built = ui::SetTextToolTip(*prune_, allocator_, rowUi_.shaper, Text(PruneToolTip));
    }

    return built ? TryAddChild(prune_) : Move(built);
}

Result<void> SkinWeightTableRow::Bind(uint32 bone) noexcept {
    const EditSkinWeightsActions* const actions = link_.Actions();
    if (actions == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    String name(allocator_);
    if (auto read = actions->ReadBoneName(bone, name); !read) {
        return read;
    }

    bone_ = bone;
    return ui::BindPlainLabel(*name_, rowUi_.shaper, Text::FromValue(name.View()), rowUi_.fontSize);
}

void SkinWeightTableRow::ShowWeight(float weight) noexcept {
    const ui::SpinBox* const spin = weight_->Spin();
    if (sliding_ || spin == nullptr || spin->IsDragging() || spin->IsEditing()) {
        return;
    }

    shown_ = weight;
    // 유한한 수라 실패하지 않는다.
    (void)weight_->SetValue(static_cast<double>(weight));
}

void SkinWeightTableRow::BeginSlide() noexcept {
    EditSkinWeightsActions* const actions = link_.Actions();
    sliding_ = actions != nullptr && actions->BeginSlide(EditSkinWeightsSlide::Scale, bone_);
}

void SkinWeightTableRow::EndSlide() noexcept {
    if (!sliding_) {
        return;
    }

    sliding_ = false;
    if (EditSkinWeightsActions* const actions = link_.Actions(); actions != nullptr) {
        actions->EndSlide();
    }
}

void SkinWeightTableRow::CommitWeight(double weight, ui::SpinCommitReason reason) noexcept {
    // 끌기는 EndSlide가 끝낸다. 글을 고치지 않고 떠날 때의 확정이 정점들을 평균으로 모으면 안 된다.
    if (reason == ui::SpinCommitReason::Spin ||
        (reason == ui::SpinCommitReason::FocusLost &&
         math::Abs(weight - static_cast<double>(shown_)) <= ShownPrecision)) {
        return;
    }

    shown_ = static_cast<float>(weight);
    if (EditSkinWeightsActions* const actions = link_.Actions(); actions != nullptr) {
        actions->SetBoneWeight(bone_, shown_);
    }
}

Vec2 SkinWeightTableRow::ComputeDesiredSize(float scale) const noexcept {
    (void)scale;
    return {0.0f, SkinWeightTable::RowHeight};
}

Result<void> SkinWeightTableRow::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    const auto place = [&](ui::Element& child, float x, Vec2 size) noexcept {
        const float y = (geometry.size.y - size.y) * 0.5f;
        return child.ArrangeIfNeeded(geometry.MakeChild(size, {1, 0, 0, 1, x, y}, {}, {}));
    };
    const ui::HeaderColumnLayout bone = header_->ColumnLayout(SkinWeightTable::BoneColumn);
    const ui::HeaderColumnLayout weight = header_->ColumnLayout(SkinWeightTable::WeightColumn);
    const ui::HeaderColumnLayout prune = header_->ColumnLayout(SkinWeightTable::PruneColumn);
    const Vec2 name = name_->GetDesiredSize();
    auto placed = place(*name_, bone.x + CellGap,
                        {math::Min(name.x, math::Max(0.0f, bone.width - CellGap * 2.0f)), name.y});
    if (placed) {
        placed = place(*weight_, weight.x, {weight.width, weight_->GetDesiredSize().y});
    }

    if (placed) {
        const Vec2 size = prune_->GetDesiredSize();
        placed = place(*prune_, prune.x + (prune.width - size.x) * 0.5f, size);
    }

    return placed;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
