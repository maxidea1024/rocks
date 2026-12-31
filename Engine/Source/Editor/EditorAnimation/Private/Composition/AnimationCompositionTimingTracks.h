#pragma once

#include "../Timeline/AnimationTimelineRowGroup.h"
#include "../Timeline/AnimationTimelineRowSource.h"
#include "../Timeline/AnimationTimingOptions.h"

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Optional.h>

namespace rocks {

struct AnimationCompositionTiming;

} // namespace rocks

namespace rocks::editor {

class AnimationCompositionEdits;
class AnimationCompositionTimingNumbers;

// 일이 일어나는 순서의 번호를 한 줄에 보인다(Docs/Design/AnimationComposition 13.16.10절). 번호
// 상자는 표시이고, 겹치는 것은 화면이 모은다(ui::TrackLane::joinsMarkers). 고르거나 끌 것은 없다.
//
// 화면에는 AnimationTimelineRowStack으로 이어 준다. edits와 numbers가 이 객체보다 오래 산다. UI
// 스레드 전용이다.
class AnimationCompositionTimingTracks final : public AnimationTimelineRowSource {
public:
    using RowMenu = Delegate<Result<void>(ui::MenuBuilder& menu)>;

    AnimationCompositionTimingTracks(AnimationCompositionEdits& edits,
                                     AnimationCompositionTimingNumbers& numbers) noexcept;
    ~AnimationCompositionTimingTracks() noexcept override;

    AnimationCompositionTimingTracks(const AnimationCompositionTimingTracks&) = delete;
    AnimationCompositionTimingTracks& operator=(const AnimationCompositionTimingTracks&) = delete;

    void SetOptions(const AnimationTimingOptions& options) noexcept;
    // 주지 않으면 줄에 메뉴가 없다.
    void SetRowMenu(RowMenu&& menu) noexcept;

    // ---- AnimationTimelineRowSource ----

    AnimationTimelineRow RowAt(usize lane) const noexcept override;
    void SetCollapsed(usize lane, bool collapsed) noexcept override;
    void ShowAllRows() noexcept override;
    Result<void> SetFilter(StringView text) noexcept override;
    Result<void> FillRowMenu(usize lane, ui::MenuBuilder& menu) noexcept override;
    void SetEditing(bool isEditing) noexcept override;

    // ---- ui::TrackLaneSource ----

    uint64 Revision() noexcept override;
    usize LaneCount() const noexcept override;
    ui::TrackLane LaneAt(usize lane) const noexcept override;
    Result<void> ReadItems(usize lane, const Interval<double>& time,
                           Array<ui::TrackItem>& out) noexcept override;
    Result<usize> FindItem(ui::TrackItemId id, ui::TrackItem& out) noexcept override;
    Result<void> MoveItems(Span<const ui::TrackItemPlace> places,
                           ui::EditChange change) noexcept override;
    Result<void> RemoveItems(Span<const ui::TrackItemId> items) noexcept override;

private:
    bool IsShown(const AnimationCompositionTiming& timing) const noexcept;
    // 번호나 보일 종류가 바뀌었으면 items_를 다시 만든다.
    Result<void> UpdateItems() noexcept;
    // index는 Timings의 자리다.
    ui::TrackItem TimingItem(uint32 index) const noexcept;
    Text TimingToolTip(uint32 index) const noexcept;

    AnimationCompositionEdits& edits_;
    AnimationCompositionTimingNumbers& numbers_;
    RowMenu rowMenu_{};
    AnimationTimingOptions options_{};

    // 줄 하나를 거르는 데만 쓴다. 머리 줄뿐이다.
    AnimationTimelineRowGroup group_;
    uint64 revision_ = 0;
    uint64 numbersRevision_ = 0;

    // 보일 번호 상자다. 확대하고 넘길 때마다 읽으므로 툴팁까지 만들어 둔다.
    Array<ui::TrackItem> items_;
    // items_를 만든 revision_이다.
    Optional<uint64> itemsRevision_{};
};

} // namespace rocks::editor
