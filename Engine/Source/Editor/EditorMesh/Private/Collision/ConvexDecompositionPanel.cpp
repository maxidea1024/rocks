#include "ConvexDecompositionPanel.h"

#include <Core/Move.h>
#include <Localization/Loc.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/ProgressBar.h>
#include <UiFramework/Controls/SpinBox.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/CommonText.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextOverflow.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

// 설정 줄 하나다.
struct ConvexDecompositionPanel::Field {
    TextLiteral name;
    TextLiteral toolTip;
    uint32 minimum = 0;
    uint32 maximum = 0;
    uint32 step = 1;
    uint32 value = 0;
};

namespace convex_decomposition_panel_file {

namespace {

// UE SConvexDecomposition의 글이다.
constexpr TextLiteral HullCountText = Loc("MeshEditor.ConvexDecomposition.HullCount", "Hull Count");
constexpr TextLiteral HullCountToolTip =
    Loc("MeshEditor.ConvexDecomposition.HullCountToolTip",
        "Maximum number of convex pieces that will be created.");
constexpr TextLiteral MaxHullVertsText =
    Loc("MeshEditor.ConvexDecomposition.MaxHullVerts", "Max Hull Verts");
constexpr TextLiteral MaxHullVertsToolTip =
    Loc("MeshEditor.ConvexDecomposition.MaxHullVertsToolTip",
        "Maximum number of vertices allowed for any generated convex hull.");
constexpr TextLiteral HullPrecisionText =
    Loc("MeshEditor.ConvexDecomposition.HullPrecision", "Hull Precision");
constexpr TextLiteral HullPrecisionToolTip =
    Loc("MeshEditor.ConvexDecomposition.HullPrecisionToolTip",
        "Number of voxels to use when generating collision.");
constexpr TextLiteral DefaultsText = Loc("MeshEditor.ConvexDecomposition.Defaults", "Defaults");

// 줄의 이름 1 : 값 3과 여백이다(UE Padding(4, 8, 0, 8)).
constexpr float NameShare = 1.0f;
constexpr float ValueShare = 3.0f;
constexpr float RowInset = 4.0f;
constexpr float RowGap = 8.0f;
constexpr float ButtonGap = 8.0f;
constexpr double PrecisionStep = 10000.0;
constexpr float ProgressHeight = 6.0f;

uint32 WholeValue(const ui::SpinBox& box) noexcept {
    // 정수 칸이라 값은 이미 정수이고 범위 안이다.
    return static_cast<uint32>(box.Value());
}

} // namespace

} // namespace convex_decomposition_panel_file

using namespace convex_decomposition_panel_file;

ConvexDecompositionPanel::ConvexDecompositionPanel(Allocator& allocator) noexcept
    : StackPanel(allocator, ui::StackDirection::Vertical), allocator_(allocator) {
}

Result<SharedPtr<ConvexDecompositionPanel>> ConvexDecompositionPanel::Make(Allocator& allocator,
                                                                           Args&& args) noexcept {
    using PanelResult = Result<SharedPtr<ConvexDecompositionPanel>>;
    if (!args.shaper || !args.onApply.IsBound() || !args.onCancel.IsBound()) {
        return PanelResult::Failure(ErrorCode::InvalidArgument);
    }

    auto panel = SharedPtr<ConvexDecompositionPanel>::TryMake(allocator, allocator);
    if (!panel) {
        return PanelResult::Failure(panel.Error());
    }

    panel.Value()->args_ = Move(args);
    if (auto built = panel.Value()->Build(); !built) {
        return PanelResult::Failure(built.Error());
    }

    return PanelResult::Success(Move(panel.Value()));
}

Result<void> ConvexDecompositionPanel::Build() noexcept {
    const ConvexDecompositionSettings defaults;
    auto count = AddField({.name = HullCountText,
                           .toolTip = HullCountToolTip,
                           .minimum = MinConvexHullCount,
                           .maximum = MaxConvexHullCount,
                           .value = defaults.hullCount});
    if (!count) {
        return Result<void>::Failure(count.Error());
    }

    hullCount_ = Move(count.Value());
    auto vertices = AddField({.name = MaxHullVertsText,
                              .toolTip = MaxHullVertsToolTip,
                              .minimum = MinConvexHullVertices,
                              .maximum = MaxConvexHullVertices,
                              .value = defaults.maxHullVertices});
    if (!vertices) {
        return Result<void>::Failure(vertices.Error());
    }

    maxHullVertices_ = Move(vertices.Value());
    auto precision = AddField({.name = HullPrecisionText,
                               .toolTip = HullPrecisionToolTip,
                               .minimum = MinConvexHullPrecision,
                               .maximum = MaxConvexHullPrecision,
                               .step = static_cast<uint32>(PrecisionStep),
                               .value = defaults.hullPrecision});
    if (!precision) {
        return Result<void>::Failure(precision.Error());
    }

    hullPrecision_ = Move(precision.Value());
    auto built = AddButtons();
    if (built) {
        built = AddProgress();
    }

    if (built) {
        SetRunning(false);
    }

    return built;
}

Result<SharedPtr<ui::SpinBox>> ConvexDecompositionPanel::AddField(const Field& field) noexcept {
    using BoxResult = Result<SharedPtr<ui::SpinBox>>;
    auto line =
        SharedPtr<ui::StackPanel>::TryMake(allocator_, allocator_, ui::StackDirection::Horizontal);
    auto label = ui::MakePlainLabel(allocator_, args_.shaper, Text(field.name), ui::NormalFontSize);
    auto marker = ui::MakeEllipsisMarker(allocator_, args_.shaper, ui::NormalFontSize);
    auto box =
        SharedPtr<ui::SpinBox>::TryMake(allocator_, allocator_, args_.shaper, args_.platform);
    if (!line || !label || !marker || !box) {
        return BoxResult::Failure(!line     ? line.Error()
                                  : !label  ? label.Error()
                                  : !marker ? marker.Error()
                                            : box.Error());
    }

    // 도움말은 설정의 설명이므로 줄인 글로 덮지 않는다.
    label.Value()->SetClipping(ui::ElementClipping::OnDemand);
    label.Value()->SetEllipsisMarker(Move(marker.Value()));
    label.Value()->SetOverflow(ui::TextOverflow::End);
    ui::SpinBox& spin = *box.Value();
    Result<void> made = spin.Initialize(ui::NormalFontSize);
    if (made) {
        made = spin.SetNumericKind(ui::NumericKind::UInt32);
    }

    if (made) {
        made = spin.SetValueRange(static_cast<double>(field.minimum),
                                  static_cast<double>(field.maximum));
    }

    if (made) {
        made = spin.SetDelta(static_cast<double>(field.step));
    }

    if (made) {
        made = spin.SetValue(static_cast<double>(field.value));
    }

    if (made) {
        made = ui::SetTextToolTip(*label.Value(), allocator_, args_.shaper, Text(field.toolTip));
    }

    if (made) {
        made = ui::SetTextToolTip(spin, allocator_, args_.shaper, Text(field.toolTip));
    }

    if (made) {
        made = line.Value()->TryAddSlot(label.Value(), {.rule = ui::StackSizeRule::Fill,
                                                        .weight = NameShare,
                                                        .alignment = ui::StackAlignment::Center});
    }

    if (made) {
        made = line.Value()->TryAddSlot(box.Value(), {.rule = ui::StackSizeRule::Fill,
                                                      .weight = ValueShare,
                                                      .alignment = ui::StackAlignment::Center,
                                                      .mainAlignment = ui::StackAlignment::Fill});
    }

    if (made) {
        made =
            TryAddSlot(line.Value(), {.before = RowGap, .after = RowGap, .crossBefore = RowInset});
    }

    return made ? BoxResult::Success(Move(box.Value())) : BoxResult::Failure(made.Error());
}

Result<void> ConvexDecompositionPanel::AddButtons() noexcept {
    auto row =
        SharedPtr<ui::StackPanel>::TryMake(allocator_, allocator_, ui::StackDirection::Horizontal);
    if (!row) {
        return Result<void>::Failure(row.Error());
    }

    ConvexDecompositionPanel* self = this;
    auto apply = AddButton(*row.Value(), Text(ui::CommonText::Apply),
                           Delegate<void()>::CreateLambda([self]() noexcept {
                               self->args_.onApply.Execute(self->Settings());
                           }));
    auto cancel = AddButton(
        *row.Value(), Text(ui::CommonText::Cancel),
        Delegate<void()>::CreateLambda([self]() noexcept { self->args_.onCancel.Execute(); }));
    auto defaults =
        AddButton(*row.Value(), Text(DefaultsText),
                  Delegate<void()>::CreateLambda([self]() noexcept { self->RestoreDefaults(); }));
    if (!apply || !cancel || !defaults) {
        return Result<void>::Failure(!apply    ? apply.Error()
                                     : !cancel ? cancel.Error()
                                               : defaults.Error());
    }

    apply_ = Move(apply.Value());
    cancel_ = Move(cancel.Value());
    defaults_ = Move(defaults.Value());
    Result<void> made = Result<void>::Success();
    if (args_.canApply.IsBound()) {
        made = apply_->BindEnabled(Move(args_.canApply));
    }

    return made ? TryAddSlot(row.Value(), {.before = ButtonGap,
                                           .after = ButtonGap,
                                           .alignment = ui::StackAlignment::Center})
                : Move(made);
}

Result<SharedPtr<ui::Button>>
ConvexDecompositionPanel::AddButton(ui::StackPanel& row, const Text& text,
                                    Delegate<void()>&& onClicked) noexcept {
    using ButtonResult = Result<SharedPtr<ui::Button>>;
    auto button = SharedPtr<ui::Button>::TryMake(allocator_, allocator_);
    auto label = ui::MakePlainLabel(allocator_, args_.shaper, text, ui::NormalFontSize);
    if (!button || !label) {
        return ButtonResult::Failure(!button ? button.Error() : label.Error());
    }

    Result<void> made =
        button.Value()->Construct({.content = label.Value(),
                                   .horizontalAlignment = ui::StackAlignment::Center,
                                   .verticalAlignment = ui::StackAlignment::Center,
                                   .onClicked = Move(onClicked)});
    if (made) {
        made = row.TryAddSlot(button.Value(), {.before = ButtonGap, .after = ButtonGap});
    }

    return made ? ButtonResult::Success(Move(button.Value())) : ButtonResult::Failure(made.Error());
}

Result<void> ConvexDecompositionPanel::AddProgress() noexcept {
    auto bar = SharedPtr<ui::ProgressBar>::TryMake(allocator_, allocator_);
    if (!bar) {
        return Result<void>::Failure(bar.Error());
    }

    if (auto made = bar.Value()->Construct(
            ui::ProgressBar::Args{.desiredSize = Vec2(0.0f, ProgressHeight)});
        !made) {
        return made;
    }

    progress_ = Move(bar.Value());
    return TryAddSlot(
        progress_,
        {.before = RowGap, .after = RowGap, .crossBefore = RowInset, .crossAfter = RowInset});
}

ConvexDecompositionSettings ConvexDecompositionPanel::Settings() const noexcept {
    return {.hullCount = WholeValue(*hullCount_),
            .maxHullVertices = WholeValue(*maxHullVertices_),
            .hullPrecision = WholeValue(*hullPrecision_)};
}

void ConvexDecompositionPanel::RestoreDefaults() noexcept {
    // 기본값은 범위 안이라 실패하지 않는다.
    const ConvexDecompositionSettings defaults;
    (void)hullCount_->SetValue(defaults.hullCount);
    (void)maxHullVertices_->SetValue(defaults.maxHullVertices);
    (void)hullPrecision_->SetValue(defaults.hullPrecision);
}

void ConvexDecompositionPanel::SetRunning(bool running) noexcept {
    running_ = running;
    apply_->SetVisibility(running ? ui::Visibility::Collapsed : ui::Visibility::Visible);
    cancel_->SetVisibility(running ? ui::Visibility::Visible : ui::Visibility::Collapsed);
    progress_->SetVisibility(running ? ui::Visibility::Visible : ui::Visibility::Collapsed);
    SetProgress(0.0f);
}

void ConvexDecompositionPanel::SetProgress(float progress) noexcept {
    (void)progress_->SetValue(progress);
}

ui::SpinBox* ConvexDecompositionPanel::HullCount() const noexcept {
    return hullCount_.Get();
}

ui::SpinBox* ConvexDecompositionPanel::MaxHullVertices() const noexcept {
    return maxHullVertices_.Get();
}

ui::SpinBox* ConvexDecompositionPanel::HullPrecision() const noexcept {
    return hullPrecision_.Get();
}

ui::Button* ConvexDecompositionPanel::ApplyButton() const noexcept {
    return apply_.Get();
}

ui::Button* ConvexDecompositionPanel::CancelButton() const noexcept {
    return cancel_.Get();
}

ui::Button* ConvexDecompositionPanel::DefaultsButton() const noexcept {
    return defaults_.Get();
}

ui::ProgressBar* ConvexDecompositionPanel::Progress() const noexcept {
    return progress_.Get();
}

} // namespace rocks::editor
