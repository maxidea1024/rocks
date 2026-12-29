#pragma once

#include <Base/Types.h>
#include <ToolElements/Time/TrackItem.h>

namespace rocks::editor {

// 타임라인의 항목과 줄의 종류다(Docs/Design/AnimationComposition 13.14.3·13.16.4절). 편집기를 연
// 동안 바뀌지 않는 번호를 종류마다 따로 세므로 종류와 함께 쓴다.
enum class AnimationTimelineItemKind : uint8 {
    None = 0,
    Section = 1,
    Segment = 2,
    // 슬롯 줄이다. 트랙 화면의 항목은 아니다.
    Track = 3,
    Event = 4,
    // 이벤트 트랙과 커브의 줄이다. 트랙 화면의 항목은 아니다.
    EventTrack = 5,
    Curve = 6,
    // 타이밍의 번호다. 고를 수 없는 표시다.
    Timing = 7,
};

// 트랙 화면이 선택을 기억하는 번호의 위 8비트가 종류이고 나머지가 번호다. 줄의
// 번호(AnimationTimelineRow::id)도 같은 꼴이다.
inline constexpr uint32 AnimationTimelineItemKindShift = 56;

// 사용 예:
//   const ui::TrackItemId id = ToTrackItemId(AnimationTimelineItemKind::Segment, number);
//   if (KindOfTrackItem(id) == AnimationTimelineItemKind::Segment) {
//       auto place = edits.FindSegment(NumberOfTrackItem(id));
//   }
constexpr ui::TrackItemId ToTrackItemId(AnimationTimelineItemKind kind, uint32 number) noexcept {
    return static_cast<ui::TrackItemId>(
        (static_cast<uint64>(kind) << AnimationTimelineItemKindShift) | number);
}

constexpr AnimationTimelineItemKind KindOfTrackItem(ui::TrackItemId id) noexcept {
    return static_cast<AnimationTimelineItemKind>(static_cast<uint64>(id) >>
                                                  AnimationTimelineItemKindShift);
}

constexpr uint32 NumberOfTrackItem(ui::TrackItemId id) noexcept {
    return static_cast<uint32>(static_cast<uint64>(id));
}

// 여러 종류를 묶은 비트다. None은 0이다.
//
// 사용 예:
//   const uint32 kinds = AnimationTimelineKinds(Kind::Event, Kind::EventTrack);
template <class... Kinds>
constexpr uint32 AnimationTimelineKinds(Kinds... kinds) noexcept {
    return ((kinds == AnimationTimelineItemKind::None ? 0u : 1u << static_cast<uint32>(kinds)) |
            ... | 0u);
}

} // namespace rocks::editor
