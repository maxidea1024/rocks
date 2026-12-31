#include "AnimationCurveTracks.h"

#include "../Timeline/AnimationTimelineItem.h"
#include "AnimationCurveColor.h"
#include "AnimationCurveEditing.h"
#include "AnimationCurveNames.h"

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Localization/Loc.h>
#include <ToolElements/Curves/CurveIcons.h>
#include <ToolElements/Curves/CurveSampling.h>
#include <ToolElements/Curves/CurveSpace.h>
#include <ToolElements/Curves/FixedCurveSource.h>
#include <ToolElements/Editing/EditPaint.h>
#include <UiCore/PaintList.h>
#include <UiCore/Styles/CoreIcons.h>

namespace rocks::editor {

namespace animation_curve_tracks {

constexpr float HeaderHeight = 24.0f;
// UE FAnimTimelineTrack_Curve의 높이다.
constexpr float CurveHeight = 32.0f;

// 값의 범위 위아래에 두는 여백의 비율이다(UE OutputZoomToFitPadding).
constexpr double ValuePadding = 0.01;
// 값이 한 가지면 가운데에 보이게 넓히는 반이다.
constexpr double FlatHalf = 0.5;
constexpr float LineThickness = 1.5f;
// 가장 높은 값과 낮은 값의 선이 줄 밖으로 잘리지 않게 비우는 자리다.
constexpr float LineInset = 2.0f;
constexpr Vec2 KeySize{7.0f, 7.0f};
constexpr float DisabledAlpha = 0.35f;

constexpr StringView RenameTitle = "Rename Curve";
// 머리 줄을 찾는 글이다. 커브의 수는 찾지 않는다.
constexpr StringView HeaderFilterName = "Curves";

constexpr TextLiteral HeaderText =
    Loc("AnimationCurves.Track.Header", "Curves ({Count})",
        {.note = "Name of the timeline row above the curves. {Count} is the number of curves."});
constexpr TextLiteral HeaderMenuText =
    Loc("AnimationCurves.Track.HeaderMenu", "Curves",
        {.note = "Button on the row above the curves of the timeline. It opens a menu."});
constexpr TextLiteral MenuText =
    Loc("AnimationCurves.Track.Menu", "Curve",
        {.note = "Button on a curve row of the timeline. It opens the menu of the curve."});
constexpr TextLiteral MetadataText =
    Loc("AnimationCurves.Track.Metadata", "Metadata",
        {.note = "Shown on the timeline row of a curve that is only a named flag."});
constexpr TextLiteral DisabledText =
    Loc("AnimationCurves.Track.Disabled", "This curve is disabled. It is not played.");

Interval<double> ShownValues(const ui::CurveSource& source) noexcept {
    // 키의 값은 비유한일 수 있다. 그러면 선은 없고 줄의 나머지는 그대로 보인다.
    const double value = source.Evaluate(0.0);
    const double resting = math::IsFinite(value) ? value : 0.0;
    const Interval<double> values = source.ValueRange().ValueOr(Interval<double>(resting, resting));
    const double size = values.Size();
    return size > ui::ViewRangeMinimumSpan
               ? Interval<double>(values.min - size * ValuePadding,
                                  values.max + size * ValuePadding)
               : Interval<double>(values.min - FlatHalf, values.max + FlatHalf);
}

ui::VectorImageKey KeyIcon(CurveInterp interp) noexcept {
    switch (interp) {
    case CurveInterp::Constant:
        return ui::icons::CurveKeyConstant;
    case CurveInterp::Cubic:
        return ui::icons::CurveKeyCubic;
    default:
        return ui::icons::CurveKeyLinear;
    }
}

} // namespace animation_curve_tracks

AnimationCurveTracks::AnimationCurveTracks(AnimationCurveEditing& editing) noexcept
    : editing_(editing), group_(editing.GetAllocator()), keys_(editing.GetAllocator()),
      points_(editing.GetAllocator()) {
}

AnimationCurveTracks::~AnimationCurveTracks() noexcept = default;

void AnimationCurveTracks::SetShowsKeys(bool shows) noexcept {
    revision_ += shows != showsKeys_ ? 1u : 0u;
    showsKeys_ = shows;
}

void AnimationCurveTracks::SetRowMenu(AnimationCurveRowMenu&& menu) noexcept {
    rowMenu_ = Move(menu);
    ++revision_;
}

// ---- 줄 ----

uint64 AnimationCurveTracks::Revision() noexcept {
    const uint64 edited = editing_.Revision();
    const bool canEdit = editing_.CanEdit();
    const bool hasChanged = edited != editingRevision_ || canEdit != canEdit_;
    editingRevision_ = edited;
    canEdit_ = canEdit;
    if (hasChanged) {
        group_.Invalidate();
    }

    // 묶음이 열린 동안에는 짓지 않는다. 줄의 수가 바뀌면 화면이 되돌릴 줄을 잃는다.
    const auto passes =
        AnimationTimelineRowGroup::RowFilter::CreateLambda([this](uint32 row) noexcept {
            if (row == AnimationTimelineRowGroup::Header) {
                return group_.Matches(animation_curve_tracks::HeaderFilterName);
            }

            const Text name = editing_.NameText(editing_.Draft().Curve(row)->name);
            return group_.Matches(name.SourcePattern());
        });
    const bool isBuilt =
        !editing_.IsEditing() && group_.Update(editing_.Draft().CurveCount(), passes);
    revision_ += hasChanged || isBuilt ? 1u : 0u;
    return revision_;
}

Optional<uint32> AnimationCurveTracks::CurveAt(usize lane) const noexcept {
    return group_.RowAt(lane);
}

AnimationTimelineRow AnimationCurveTracks::RowAt(usize lane) const noexcept {
    using namespace animation_curve_tracks;
    AnimationTimelineRow row;
    if (lane >= group_.Count()) {
        return row;
    }

    const AnimationCurveDraft& draft = editing_.Draft();
    if (group_.IsHeader(lane)) {
        row.name = HeaderText.Format({{"Count", static_cast<int64>(draft.CurveCount())}});
        row.hasChildren = group_.HasArrow(draft.CurveCount());
        row.isCollapsed = row.hasChildren && group_.IsCollapsed();
        row.menuLabel = rowMenu_.IsBound() ? Text(HeaderMenuText) : Text();
        return row;
    }

    const uint32 index = *group_.RowAt(lane);
    const SharedPtr<const ClipCurve> curve = draft.Curve(index);
    if (!curve) {
        return row;
    }

    row.id = ToTrackItemId(AnimationTimelineItemKind::Curve, editing_.CurveNumber(index));
    row.name = editing_.NameText(curve->name);
    row.depth = 1;
    row.canRename = canEdit_;
    row.menuLabel = rowMenu_.IsBound() ? Text(MenuText) : Text();
    row.toolTip = curve->disabled ? Text(DisabledText) : Text();
    if (Text issue = editing_.IssueText(index); !issue.IsEmpty()) {
        row.icon = ui::icons::Error;
        row.iconColor = ui::ColorRef::FromTheme(ui::ThemeSlot::Error);
        row.iconToolTip = Move(issue);
    }

    return row;
}

void AnimationCurveTracks::SetCollapsed(usize lane, bool collapsed) noexcept {
    group_.SetCollapsed(lane, collapsed);
}

void AnimationCurveTracks::ShowAllRows() noexcept {
    group_.ShowAll();
}

Result<void> AnimationCurveTracks::SetFilter(StringView text) noexcept {
    return group_.SetFilter(text);
}

Result<void> AnimationCurveTracks::FillRowMenu(usize lane, ui::MenuBuilder& menu) noexcept {
    if (lane >= group_.Count() || !rowMenu_.IsBound()) {
        return Result<void>::Success();
    }

    const Optional<uint32> curve = CurveAt(lane);
    return rowMenu_.Execute(
        curve ? Optional<uint32>(editing_.CurveNumber(*curve)) : Optional<uint32>(), menu);
}

void AnimationCurveTracks::SetEditing(bool isEditing) noexcept {
    // 줄에 끌 것이 없다.
    (void)isEditing;
}

Text AnimationCurveTracks::RenameProblem(ui::TrackItemId row, StringView name) const noexcept {
    return AnimationCurveNameProblem(editing_, name, Optional<uint32>(NumberOfTrackItem(row)));
}

void AnimationCurveTracks::RenameRow(ui::TrackItemId row, StringView name) noexcept {
    // 다시 읽어야 번호가 지금 에셋의 자리를 가리킨다.
    (void)editing_.Revision();
    NamePool* const names = editing_.Names();
    const Optional<uint32> curve = KindOfTrackItem(row) == AnimationTimelineItemKind::Curve
                                       ? editing_.FindCurve(NumberOfTrackItem(row))
                                       : Optional<uint32>();
    const auto interned =
        names != nullptr ? names->TryIntern(name) : Result<Name>::Failure(ErrorCode::NotReady);
    if (!curve || !interned) {
        return;
    }

    // 실패는 editing_이 알린다. 그 알림이 창을 닫을 수 있으므로 뒤에서 아무것도 하지 않는다.
    (void)editing_.Edit(animation_curve_tracks::RenameTitle,
                        AnimationCurveEdit::CreateLambda([curve = *curve, value = interned.Value()](
                                                             AnimationCurveDraft& draft) noexcept {
                            return draft.RenameCurve(curve, value);
                        }));
}

usize AnimationCurveTracks::LaneCount() const noexcept {
    return group_.Count();
}

ui::TrackLane AnimationCurveTracks::LaneAt(usize lane) const noexcept {
    using namespace animation_curve_tracks;
    ui::TrackLane shape;
    const Optional<uint32> index = CurveAt(lane);
    const SharedPtr<const ClipCurve> curve =
        index ? editing_.Draft().Curve(*index) : SharedPtr<const ClipCurve>();
    shape.height = index ? CurveHeight : HeaderHeight;
    shape.readOnly = !canEdit_;
    shape.sourcePainted = curve && !curve->metadata;
    return shape;
}

Text AnimationCurveTracks::LaneCaption(usize lane) const noexcept {
    const Optional<uint32> index = CurveAt(lane);
    const SharedPtr<const ClipCurve> curve =
        index ? editing_.Draft().Curve(*index) : SharedPtr<const ClipCurve>();
    return curve && curve->metadata ? Text(animation_curve_tracks::MetadataText) : Text();
}

// ---- 그림 ----

Result<void> AnimationCurveTracks::PaintLane(usize lane, ui::PaintList& list,
                                             const ui::Geometry& area, const Interval<double>& time,
                                             int32 layer) noexcept {
    using namespace animation_curve_tracks;
    const Optional<uint32> index = CurveAt(lane);
    const SharedPtr<const ClipCurve> curve =
        index ? editing_.Draft().Curve(*index) : SharedPtr<const ClipCurve>();
    if (!curve || curve->metadata || area.size.y <= LineInset * 2.0f) {
        return Result<void>::Success();
    }

    const Text name = editing_.NameText(curve->name);
    const LinearColor color = ui::WithAlpha(AnimationCurveColor(name.SourcePattern(), list.Theme()),
                                            curve->disabled ? DisabledAlpha : 1.0f);
    ui::FixedCurveSource source(curve->curve, Text(), color);
    ui::CurveSpace space;
    auto done = space.SetView(time, ShownValues(source));
    space.SetSize({area.size.x, area.size.y - LineInset * 2.0f});
    done = done ? source.ReadKeys(keys_) : Move(done);
    done = done ? ui::SampleCurve(source, keys_.View(), space, points_) : Move(done);
    if (!done) {
        return done;
    }

    const ui::Geometry inner = area.MakeChild(space.Size(), {1, 0, 0, 1, 0, LineInset}, {}, {});
    done = list.TryAddLines(inner, points_.View(), {.color = color, .thickness = LineThickness},
                            layer);
    const float reach = KeySize.x * 0.5f;
    for (usize key = 0; done && showsKeys_ && key < keys_.Size(); ++key) {
        if (!math::IsFinite(keys_[key].value)) {
            continue;
        }

        const Vec2 at = space.ToPixel(keys_[key].time, keys_[key].value);
        if (at.x < -reach || at.x > space.Size().x + reach) {
            continue;
        }

        const Vec2 corner = at - KeySize * 0.5f;
        done = list.TryAddBrush(inner.MakeChild(KeySize, {1, 0, 0, 1, corner.x, corner.y}, {}, {}),
                                ui::Brush::Vector(KeyIcon(keys_[key].shape.interp), KeySize), color,
                                layer);
    }

    return done;
}

// ---- 항목 ----

Result<void> AnimationCurveTracks::ReadItems(usize lane, const Interval<double>& time,
                                             Array<ui::TrackItem>& out) noexcept {
    (void)lane;
    (void)time;
    (void)out;
    return Result<void>::Success();
}

Result<usize> AnimationCurveTracks::FindItem(ui::TrackItemId id, ui::TrackItem& out) noexcept {
    (void)id;
    (void)out;
    return Result<usize>::Failure(ErrorCode::NotFound);
}

Result<void> AnimationCurveTracks::MoveItems(Span<const ui::TrackItemPlace> places,
                                             ui::EditChange change) noexcept {
    (void)change;
    return places.IsEmpty() ? Result<void>::Success()
                            : Result<void>::Failure(ErrorCode::Unsupported);
}

Result<void> AnimationCurveTracks::RemoveItems(Span<const ui::TrackItemId> items) noexcept {
    return items.IsEmpty() ? Result<void>::Success()
                           : Result<void>::Failure(ErrorCode::Unsupported);
}

} // namespace rocks::editor
