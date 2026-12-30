#include "MorphTargetRow.h"

#include "../EditorMeshLog.h"
#include "MorphTargetList.h"
#include "MorphTargetState.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <Localization/Loc.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <SkeletonView/SkeletonNameHighlight.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Controls/SpinBox.h>
#include <UiFramework/Lists/HeaderRow.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextOverflow.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace morph_target_row_file {

namespace {

constexpr TextLiteral ImportedSuffix =
    Loc("MorphTargets.Suffix.Imported", "(Imported with LOD geometry)");
constexpr TextLiteral FileSuffix = Loc("MorphTargets.Suffix.File", "(Imported by File)");
constexpr TextLiteral EmptySuffix =
    Loc("MorphTargets.Suffix.Empty", "(Empty or invalid Morph Data)");
constexpr TextLiteral ImportedToolTip =
    Loc("MorphTargets.ToolTip.Imported", "This morph target was imported with the LOD geometry.");
constexpr TextLiteral LodImportedToolTip =
    Loc("MorphTargets.ToolTip.LodImported", "LOD {Lod} was imported with the LOD geometry");
constexpr TextLiteral FileToolTip =
    Loc("MorphTargets.ToolTip.File", "This morph target was imported from source filename: {File}");
constexpr TextLiteral LodFileToolTip =
    Loc("MorphTargets.ToolTip.LodFile", "LOD {Lod} was imported from source filename: {File}");
constexpr TextLiteral NextLineToolTip = Loc("MorphTargets.ToolTip.NextLine", "{Lines}\n{Line}");
constexpr TextLiteral NotDrawnToolTip =
    Loc("MorphTargets.ToolTip.NotDrawn", "Save the mesh to preview this morph target.");

constexpr float CellGap = 4.0f;
// 가중치 칸은 행의 위아래를 이만큼 남긴다.
constexpr float WeightInset = 1.0f;
// 끄는 범위의 끝이다(UE 슬라이더 −1..1).
constexpr double SliderLimit = 1.0;

Text SourceLineOf(const MorphTargetState& state, Name target, uint32 lod) noexcept {
    const auto number = static_cast<int64>(lod);
    const MorphTargetFile* const file = state.FindFile(target, lod);
    if (file == nullptr) {
        return lod == 0 ? Text(ImportedToolTip) : LodImportedToolTip.Format({{"Lod", number}});
    }

    const Text path = Text::FromValue(file->path.View());
    return lod == 0 ? FileToolTip.Format({{"File", path}})
                    : LodFileToolTip.Format({{"Lod", number}, {"File", path}});
}

Text ToolTipOf(const MorphTargetState& state, const MorphTargetEntry& entry) noexcept {
    Text lines;
    for (uint32 lod = 0; lod < SkeletalMeshMaxLods; ++lod) {
        if (!entry.HasLod(lod)) {
            continue;
        }

        Text line = SourceLineOf(state, entry.name, lod);
        lines = lines.IsEmpty() ? Move(line)
                                : NextLineToolTip.Format({{"Lines", lines}, {"Line", line}});
    }

    return lines;
}

Result<void> PlaceCell(ui::Element& child, const ui::Geometry& row, float x, Vec2 size) noexcept {
    return child.ArrangeIfNeeded(
        row.MakeChild(size, {1, 0, 0, 1, x, (row.size.y - size.y) * 0.5f}, {}, {}));
}

} // namespace

} // namespace morph_target_row_file

using namespace morph_target_row_file;

MorphTargetRow::MorphTargetRow(Allocator& allocator, MorphTargetList& list) noexcept
    : Element(allocator), allocator_(allocator), list_(list) {
}

MorphTargetRow::~MorphTargetRow() noexcept {
    if (weight_) {
        weight_->SetOnDragBegin({});
        weight_->SetOnDragEnd({});
        weight_->SetOnDragCanceled({});
        weight_->SetOnChanged({});
        weight_->SetOnCommitted({});
        automatic_->SetOnChanged({});
    }
}

Result<void> MorphTargetRow::Initialize() noexcept {
    if (weight_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto name = SharedPtr<ui::TextLabel>::TryMake(allocator_, allocator_);
    auto suffix = SharedPtr<ui::TextLabel>::TryMake(allocator_, allocator_);
    auto automatic = SharedPtr<ui::CheckBox>::TryMake(allocator_, allocator_);
    auto vertices = SharedPtr<ui::TextLabel>::TryMake(allocator_, allocator_);
    if (!name || !suffix || !automatic || !vertices) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    auto ready = TryAddChild(name.Value());
    if (ready) {
        ready = TryAddChild(suffix.Value());
    }

    if (ready) {
        ready = TryAddChild(automatic.Value());
    }

    if (ready) {
        ready = TryAddChild(vertices.Value());
    }

    if (!ready) {
        return ready;
    }

    name_ = Move(name.Value());
    suffix_ = Move(suffix.Value());
    automatic_ = Move(automatic.Value());
    vertices_ = Move(vertices.Value());
    // 이름과 상태 글은 도움말을 받는다. 누름은 행이 처리하지 않아 목록으로 올라간다.
    vertices_->SetVisibility(ui::Visibility::HitTestInvisible);
    name_->SetClipping(ui::ElementClipping::OnDemand);
    vertices_->SetClipping(ui::ElementClipping::OnDemand);
    // 이름의 도움말은 가져온 파일이므로(BindToolTips) 줄인 글로 덮지 않는다.
    auto marker = ui::MakeEllipsisMarker(allocator_, list_.Shaper(), ui::NormalFontSize);
    if (!marker) {
        return Result<void>::Failure(marker.Error());
    }

    name_->SetEllipsisMarker(Move(marker.Value()));
    name_->SetOverflow(ui::TextOverflow::End);
    ready = ui::EnableEllipsis(*suffix_, allocator_, list_.Shaper(), ui::NormalFontSize);
    return ready ? BuildWeight() : Move(ready);
}

Result<void> MorphTargetRow::BuildWeight() noexcept {
    auto weight = SharedPtr<ui::SpinBox>::TryMake(allocator_, allocator_, list_.Shaper(),
                                                  list_.PlatformServices());
    if (!weight) {
        return Result<void>::Failure(weight.Error());
    }

    ui::SpinBox& spin = *weight.Value();
    auto ready = spin.Initialize(ui::NormalFontSize);
    if (ready) {
        ready = spin.SetNumericKind(ui::NumericKind::Float);
    }

    if (ready) {
        ready = TryAddChild(weight.Value());
    }

    if (!ready) {
        return ready;
    }

    spin.SetOnDragBegin(Delegate<void()>::CreateRaw(this, &MorphTargetRow::HandleDragBegin));
    spin.SetOnDragEnd(Delegate<void(double)>::CreateLambda([this](double) noexcept {
        drag_ = {};
        SyncWeight();
    }));
    spin.SetOnDragCanceled(Delegate<void()>::CreateRaw(this, &MorphTargetRow::HandleDragCanceled));
    spin.SetOnChanged(Delegate<void(double)>::CreateRaw(this, &MorphTargetRow::HandleChanged));
    spin.SetOnCommitted(Delegate<void(double, ui::SpinCommitReason)>::CreateRaw(
        this, &MorphTargetRow::HandleCommitted));
    automatic_->SetOnChanged(
        Delegate<void(ui::CheckState)>::CreateRaw(this, &MorphTargetRow::HandleAutomatic));
    weight_ = Move(weight.Value());
    return Result<void>::Success();
}

Result<void> MorphTargetRow::Bind(ui::TableItem item) noexcept {
    const MorphTargetInfo* const info = list_.InfoOf(item.key);
    if (!weight_ || info == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    item_ = item;
    target_ = info->entry.name;
    auto bound = BindName(*info);
    if (bound) {
        bound = BindToolTips(*info);
    }

    if (bound) {
        bound = ui::BindPlainLabel(*vertices_, list_.Shaper(),
                                   info->vertices.HasValue() ? Text::Integer(info->vertices.Value())
                                                             : Text::FromValue(StringView()),
                                   ui::NormalFontSize);
    }

    weight_->SetEnabled(info->drawn);
    automatic_->SetEnabled(info->drawn);
    SyncWeight();
    InvalidateLayout();
    return bound;
}

Result<void> MorphTargetRow::BindName(const MorphTargetInfo& info) noexcept {
    String text(allocator_);
    auto bound = list_.State().AppendName(info.entry.name, text);
    if (bound) {
        bound = ui::BindPlainLabel(*name_, list_.Shaper(), Text::FromValue(text.View()),
                                   ui::NormalFontSize);
    }

    if (bound) {
        bound =
            HighlightSkeletonName(allocator_, *name_, text.View(), text.View(), list_.SearchText());
    }

    if (bound) {
        const bool fromFile = list_.State().FindFile(info.entry.name, 0) != nullptr;
        const TextLiteral& suffix = !info.entry.HasLod(0) ? EmptySuffix
                                    : fromFile            ? FileSuffix
                                                          : ImportedSuffix;
        bound = ui::BindPlainLabel(*suffix_, list_.Shaper(), Text(suffix), ui::NormalFontSize);
    }

    return bound;
}

Result<void> MorphTargetRow::BindToolTips(const MorphTargetInfo& info) noexcept {
    auto bound = ui::SetTextToolTip(*name_, allocator_, list_.Shaper(),
                                    ToolTipOf(list_.State(), info.entry));
    const Text blocked = info.drawn ? Text() : Text(NotDrawnToolTip);
    if (bound) {
        bound = ui::SetTextToolTip(*weight_, allocator_, list_.Shaper(), blocked);
    }

    if (bound) {
        bound = ui::SetTextToolTip(*automatic_, allocator_, list_.Shaper(), blocked);
    }

    return bound;
}

// ---- 가중치 ----

float MorphTargetRow::ShownWeight(Name target) const noexcept {
    const Optional<float> weight = list_.State().Weight(target);
    // Auto인 morph는 0으로 보인다.
    return weight.HasValue() ? weight.Value() : 0.0f;
}

void MorphTargetRow::SyncWeight() noexcept {
    if (!weight_) {
        return;
    }

    auto shown =
        automatic_->SetState(list_.State().Weight(target_).HasValue() ? ui::CheckState::Unchecked
                                                                      : ui::CheckState::Checked);
    if (shown && !drag_.HasValue() && !weight_->IsDragging() && !weight_->IsEditing()) {
        weightTarget_ = target_;
        const double limit = MorphTargetState::MaxWeight();
        const double slider = math::Min(SliderLimit, limit);
        // 상한이 작아져도 두 범위가 엇갈리지 않게 끄는 범위를 먼저 푼다.
        shown = weight_->SetSliderRange({}, {});
        if (shown) {
            shown = weight_->SetValueRange(-limit, limit);
        }

        if (shown) {
            shown = weight_->SetSliderRange(-slider, slider);
        }

        if (shown) {
            shown = weight_->SetValue(ShownWeight(target_));
        }
    }

    if (!shown) {
        Log::Warning(LogEditorMesh, "A morph target weight could not be shown: {Error}",
                     ErrorCodeName(shown.Error()));
    }
}

void MorphTargetRow::HandleDragBegin() noexcept {
    drag_ = Drag{.prior = list_.State().Weight(weightTarget_)};
}

void MorphTargetRow::HandleDragCanceled() noexcept {
    if (drag_.HasValue()) {
        drag_.Value().canceled = true;
    }
}

void MorphTargetRow::RestoreWeight(Name target, Optional<float> prior) noexcept {
    if (prior.HasValue()) {
        list_.State().SetWeight(Span<const Name>(&target, 1), prior.Value());
    } else {
        list_.State().SetAutomatic(Span<const Name>(&target, 1), true);
    }
}

void MorphTargetRow::HandleChanged(double value) noexcept {
    // 확정은 HandleCommitted가 이미 썼다. 끌거나 치는 중에 휠을 돌리는 동안에는 이 morph만
    // 따라간다.
    const float weight = static_cast<float>(value);
    if (drag_.HasValue()) {
        list_.State().SetWeight(Span<const Name>(&weightTarget_, 1), weight);
        return;
    }

    if (!weight_->IsEditing() || weight == ShownWeight(weightTarget_)) {
        return;
    }

    if (!wheel_.HasValue()) {
        wheel_ = Wheel{.prior = list_.State().Weight(weightTarget_)};
    }

    if (weight == wheel_.Value().Shown()) {
        // 앞의 값으로 돌아왔다(Esc). 바꾸지 않은 것과 같다.
        const Wheel wheel = wheel_.Value();
        wheel_ = {};
        RestoreWeight(weightTarget_, wheel.prior);
    } else {
        list_.State().SetWeight(Span<const Name>(&weightTarget_, 1), weight);
    }
}

void MorphTargetRow::HandleCommitted(double value, ui::SpinCommitReason reason) noexcept {
    const Name target = weightTarget_;
    const Optional<Wheel> wheel = wheel_;
    wheel_ = {};
    if (drag_.HasValue() && reason != ui::SpinCommitReason::Spin) {
        // 끄는 중의 화살표 키다. 끌기는 이어진다.
        list_.State().SetWeight(Span<const Name>(&target, 1), static_cast<float>(value));
        return;
    }

    if (drag_.HasValue()) {
        const Drag drag = drag_.Value();
        drag_ = {};
        if (!drag.canceled) {
            list_.WriteWeight(target, static_cast<float>(value));
        } else {
            // 그만둔 끌기는 앞의 값으로 되돌린다.
            RestoreWeight(target, drag.prior);
        }
    } else if (reason == ui::SpinCommitReason::FocusLost && wheel.HasValue() &&
               static_cast<float>(value) == wheel.Value().Shown()) {
        // 글을 앞의 값으로 고치고 나갔다.
        RestoreWeight(target, wheel.Value().prior);
    } else if (reason != ui::SpinCommitReason::FocusLost || wheel.HasValue() ||
               static_cast<float>(value) != ShownWeight(target)) {
        // 칸을 지나가기만 한 초점은 Auto를 끄지 않는다.
        list_.WriteWeight(target, static_cast<float>(value));
    }

    SyncWeight();
}

void MorphTargetRow::HandleAutomatic(ui::CheckState state) noexcept {
    list_.WriteAutomatic(target_, state == ui::CheckState::Checked);
}

// ---- 부품과 배치 ----

ui::TextLabel* MorphTargetRow::NameLabel() const noexcept {
    return name_.Get();
}

ui::TextLabel* MorphTargetRow::Suffix() const noexcept {
    return suffix_.Get();
}

ui::SpinBox* MorphTargetRow::Weight() const noexcept {
    return weight_.Get();
}

ui::CheckBox* MorphTargetRow::Automatic() const noexcept {
    return automatic_.Get();
}

ui::TextLabel* MorphTargetRow::Vertices() const noexcept {
    return vertices_.Get();
}

Vec2 MorphTargetRow::ComputeDesiredSize(float) const noexcept {
    return {0, MorphTargetRowHeight};
}

Result<void> MorphTargetRow::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!weight_ || list_.Header() == nullptr) {
        return Result<void>::Success();
    }

    const ui::HeaderRow& header = *list_.Header();
    const ui::HeaderColumnLayout nameColumn = header.ColumnLayout(MorphTargetNameColumn);
    const float end = nameColumn.x + nameColumn.width - CellGap;
    float x = nameColumn.x + CellGap;
    const Vec2 name = name_->GetDesiredSize();
    const float nameWidth = math::Min(name.x, math::Max(0.0f, end - x));
    auto placed = PlaceCell(*name_, geometry, x, {nameWidth, name.y});
    x += nameWidth + CellGap;
    if (placed) {
        // 자리가 모자라면 꼬리글이 먼저 잘린다.
        const Vec2 suffix = suffix_->GetDesiredSize();
        placed = PlaceCell(*suffix_, geometry, x,
                           {math::Min(suffix.x, math::Max(0.0f, end - x)), suffix.y});
    }

    if (placed) {
        const ui::HeaderColumnLayout column = header.ColumnLayout(MorphTargetWeightColumn);
        placed = PlaceCell(*weight_, geometry, column.x + CellGap,
                           {math::Max(0.0f, column.width - CellGap * 2.0f),
                            math::Max(0.0f, geometry.size.y - WeightInset * 2.0f)});
    }

    if (placed) {
        const ui::HeaderColumnLayout column = header.ColumnLayout(MorphTargetAutoColumn);
        placed = PlaceCell(*automatic_, geometry, column.x + CellGap, automatic_->GetDesiredSize());
    }

    if (placed) {
        const ui::HeaderColumnLayout column = header.ColumnLayout(MorphTargetVerticesColumn);
        const Vec2 size = vertices_->GetDesiredSize();
        placed =
            PlaceCell(*vertices_, geometry, column.x + CellGap,
                      {math::Min(size.x, math::Max(0.0f, column.width - CellGap * 2.0f)), size.y});
    }

    return placed;
}

} // namespace rocks::editor
