#pragma once

#include <Base/Types.h>
#include <ToolElements/Time/TrackItem.h>

namespace rocks::editor {

// 컴포지션 편집기가 번호를 주는 것들이다(Docs/Design/AnimationComposition 13.14.3절). 번호는
// 종류마다 따로 세므로 종류와 함께 쓴다.
enum class AnimationCompositionItemKind : uint8 {
    None = 0,
    Section = 1,
    Segment = 2,
    // 슬롯 줄이다. 트랙 화면의 항목은 아니다.
    Track = 3,
    Event = 4,
    // 이벤트 트랙과 커브의 줄이다. 트랙 화면의 항목은 아니다. 메뉴를 연 뒤나 이름을 고치는 동안
    // 같은 줄인지 알 때 쓴다.
    EventTrack = 5,
    Curve = 6,
};

// 트랙 화면이 선택을 기억하는 번호의 위 8비트가 종류이고 나머지가 번호다.
inline constexpr uint32 AnimationCompositionItemKindShift = 56;

// 사용 예:
//   const ui::TrackItemId id = ToTrackItemId(AnimationCompositionItemKind::Segment, number);
//   if (KindOfTrackItem(id) == AnimationCompositionItemKind::Segment) {
//       auto place = edits.FindSegment(NumberOfTrackItem(id));
//   }
constexpr ui::TrackItemId ToTrackItemId(AnimationCompositionItemKind kind, uint32 number) noexcept {
    return static_cast<ui::TrackItemId>(
        (static_cast<uint64>(kind) << AnimationCompositionItemKindShift) | number);
}

constexpr AnimationCompositionItemKind KindOfTrackItem(ui::TrackItemId id) noexcept {
    return static_cast<AnimationCompositionItemKind>(static_cast<uint64>(id) >>
                                                     AnimationCompositionItemKindShift);
}

constexpr uint32 NumberOfTrackItem(ui::TrackItemId id) noexcept {
    return static_cast<uint32>(static_cast<uint64>(id));
}

} // namespace rocks::editor
