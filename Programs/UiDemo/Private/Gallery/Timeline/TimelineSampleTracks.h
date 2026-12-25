#pragma once

#include <Core/Containers/Array.h>
#include <Core/Text/StringView.h>
#include <ToolElements/Time/TrackLaneSource.h>

// 타임라인 탭의 트랙 자료다(Docs/Design/UiToolkit 53.12.8절 — 시퀀스를 흉내 낸 메모리 견본).
namespace rocks::ui::gallery {

class TimelineSampleTracks final : public TrackLaneSource {
public:
    static constexpr float LaneHeight = 26;
    // 카메라, 배우 애니메이션, 배우 위치, 빛, 소리, 잠긴 자막의 차례다.
    static constexpr StringView LaneNames[] = {"Camera Cuts", "Animation", "Transform",
                                               "Light Color", "Audio",     "Subtitles (locked)"};
    static constexpr usize LaneTotal = sizeof(LaneNames) / sizeof(LaneNames[0]);
    static constexpr usize LockedLane = LaneTotal - 1;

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
        StringView name;
    };

    static TrackItem Read(const Item& item) noexcept;
    // 없으면 items_.Size()다.
    usize IndexOf(TrackItemId id) const noexcept;

    Array<Item> items_;
    uint64 revision_ = 1;
};

} // namespace rocks::ui::gallery
