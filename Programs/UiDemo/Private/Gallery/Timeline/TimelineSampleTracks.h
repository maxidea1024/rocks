#pragma once

#include <Core/Containers/Array.h>
#include <Core/Text/StringView.h>
#include <ToolElements/Time/TrackLaneSource.h>

// 타임라인 탭의 트랙 자료다(Docs/Design/UiToolkit 53.12.8절 — 시퀀스를 흉내 낸 메모리 견본).
namespace rocks::ui::gallery {

class TimelineSampleTracks final : public TrackLaneSource {
public:
    static constexpr float LaneHeight = 26;
    static constexpr float AnimationLaneHeight = 40;
    static constexpr float LaneHeightOf(usize lane) noexcept {
        return lane == AnimationLane ? AnimationLaneHeight : LaneHeight;
    }

    static constexpr StringView LaneNames[] = {
        "Camera Cuts",        "Animation", "Transform", "Light Color", "Audio",
        "Subtitles (locked)", "Sections",  "Events 1",  "Events 2",    "Loudness"};
    static constexpr usize LaneTotal = sizeof(LaneNames) / sizeof(LaneNames[0]);
    // 막대를 두 단에 번갈아 놓는다.
    static constexpr usize AnimationLane = 1;
    static constexpr usize LockedLane = 5;
    // 이름 상자가 있는 표시들이다. 하나는 남아야 한다.
    static constexpr usize SectionLane = 6;
    // 두 줄 사이로 이벤트를 옮길 수 있다. 같은 시간에 여럿이 있어도 된다.
    static constexpr usize FirstEventLane = 7;
    static constexpr usize LastEventLane = 8;
    // 이 견본이 직접 그리는 줄이다.
    static constexpr usize PaintedLane = 9;

    explicit TimelineSampleTracks(Allocator& allocator) noexcept;

    // 견본 항목을 채운다. 한 번만 부른다. 오류: 할당 실패.
    Result<void> Fill() noexcept;

    uint64 Revision() noexcept override;
    usize LaneCount() const noexcept override;
    TrackLane LaneAt(usize lane) const noexcept override;
    Result<void> ReadItems(usize lane, const Interval<double>& time,
                           Array<TrackItem>& out) noexcept override;
    Result<usize> FindItem(TrackItemId id, TrackItem& out) noexcept override;
    Result<void> MoveItems(Span<const TrackItemPlace> places, EditChange change) noexcept override;
    Result<void> RemoveItems(Span<const TrackItemId> items) noexcept override;
    // 표시, 막대, 키는 같은 종류끼리만 함께 옮긴다.
    bool CanMove(TrackItemId pressed, TrackItemId item, TrackItemPart part) noexcept override;
    bool CanMoveToLane(TrackItemId item, usize lane) noexcept override;
    Result<void> ReadSnapTimes(TrackItemId pressed, Array<TrackSnapTime>& out) noexcept override;
    void KeepRequired(Array<TrackItemId>& items) noexcept override;
    Result<void> PaintLane(usize lane, PaintList& list, const Geometry& area,
                           const Interval<double>& time, int32 layer) noexcept override;

private:
    struct Item {
        TrackItemId id = TrackItemId::None;
        usize lane = 0;
        TrackItemKind kind = TrackItemKind::Key;
        double start = 0;
        double end = 0;
        LinearColor color;
        CurveInterp interp = CurveInterp::Cubic;
        // 정적 글자를 가리킨다.
        StringView name{};
        VectorImageKey icon{};
        uint8 tier = 0;
    };

    static TrackItem Read(const Item& item) noexcept;
    Result<void> Add(const Item& item) noexcept;
    // 없으면 items_.Size()다.
    usize IndexOf(TrackItemId id) const noexcept;

    Array<Item> items_;
    uint64 revision_ = 1;
};

} // namespace rocks::ui::gallery
