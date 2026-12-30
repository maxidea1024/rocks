#pragma once

#include "../Timeline/AnimationTimelineRowGroup.h"
#include "../Timeline/AnimationTimelineRowSource.h"

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Math/Vector2.h>
#include <Core/Optional.h>
#include <ToolElements/Curves/CurveKeyView.h>

namespace rocks::editor {

class AnimationCurveEditing;

// 줄의 메뉴를 채운다. curve는 커브의 번호(AnimationCurveEditing::CurveNumber)이고, 머리 줄이면 비어
// 있다. 메뉴를 연 뒤 커브가 없어질 수 있으므로 명령을 할 때 다시 찾는다.
using AnimationCurveRowMenu =
    Delegate<Result<void>(const Optional<uint32>& curve, ui::MenuBuilder& menu)>;

// 커브의 줄을 타임라인 화면에 준다(Docs/Design/AnimationComposition 13.16.9절). 맨 위에 Curves 머리
// 줄이 있고 그 아래가 커브다. 커브는 줄의 높이에 맞춘 작은 그림이고, 메타데이터는 글만 있다. 줄에
// 항목이 없으므로 고르거나 끌 것도 없다. 값은 Curve Editor가 고친다.
//
// 화면에는 AnimationTimelineRowStack으로 이어 준다. editing이 이 객체보다 오래 산다. UI 스레드
// 전용이다.
class AnimationCurveTracks final : public AnimationTimelineRowSource {
public:
    explicit AnimationCurveTracks(AnimationCurveEditing& editing) noexcept;
    ~AnimationCurveTracks() noexcept override;

    AnimationCurveTracks(const AnimationCurveTracks&) = delete;
    AnimationCurveTracks& operator=(const AnimationCurveTracks&) = delete;

    // 그림에 키도 그릴지다.
    void SetShowsKeys(bool shows) noexcept;
    // 주지 않으면 줄에 메뉴가 없다.
    void SetRowMenu(AnimationCurveRowMenu&& menu) noexcept;

    // lane의 커브(Draft의 자리)다. 머리 줄이거나 없는 줄이면 비어 있다.
    Optional<uint32> CurveAt(usize lane) const noexcept;

    // ---- AnimationTimelineRowSource ----

    AnimationTimelineRow RowAt(usize lane) const noexcept override;
    void SetCollapsed(usize lane, bool collapsed) noexcept override;
    void ShowAllRows() noexcept override;
    Result<void> SetFilter(StringView text) noexcept override;
    Result<void> FillRowMenu(usize lane, ui::MenuBuilder& menu) noexcept override;
    void SetEditing(bool isEditing) noexcept override;
    Text RenameProblem(ui::TrackItemId row, StringView name) const noexcept override;
    void RenameRow(ui::TrackItemId row, StringView name) noexcept override;

    // ---- ui::TrackLaneSource ----

    uint64 Revision() noexcept override;
    usize LaneCount() const noexcept override;
    ui::TrackLane LaneAt(usize lane) const noexcept override;
    Text LaneCaption(usize lane) const noexcept override;
    Result<void> ReadItems(usize lane, const Interval<double>& time,
                           Array<ui::TrackItem>& out) noexcept override;
    Result<usize> FindItem(ui::TrackItemId id, ui::TrackItem& out) noexcept override;
    Result<void> MoveItems(Span<const ui::TrackItemPlace> places,
                           ui::EditChange change) noexcept override;
    Result<void> RemoveItems(Span<const ui::TrackItemId> items) noexcept override;
    Result<void> PaintLane(usize lane, ui::PaintList& list, const ui::Geometry& area,
                           const Interval<double>& time, int32 layer) noexcept override;

private:
    AnimationCurveEditing& editing_;
    AnimationCurveRowMenu rowMenu_{};
    bool showsKeys_ = false;

    AnimationTimelineRowGroup group_;
    uint64 revision_ = 0;
    uint64 editingRevision_ = 0;
    bool canEdit_ = false;

    // 그릴 때 다시 쓰는 자리다.
    Array<ui::CurveKeyView> keys_;
    Array<Vec2> points_;
};

} // namespace rocks::editor
