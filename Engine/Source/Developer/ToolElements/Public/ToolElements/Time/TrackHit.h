#pragma once

#include <ToolElements/Time/TrackItem.h>

namespace rocks::ui {

// 트랙 항목에서 잡는 자리다.
enum class TrackItemPart : uint8 {
    // 키나 막대의 몸이다. 끌면 옮긴다.
    Body,
    // 막대의 양 끝이다. 끌면 자른다.
    Start,
    End,
    // 이름 앞의 아이콘이다. 끌면 몸과 같다.
    Icon,
};

// 포인터가 가리키는 항목이다. id가 None이면 빈 곳이다.
struct TrackHit {
    TrackItemId id = TrackItemId::None;
    TrackItemPart part = TrackItemPart::Body;

    friend constexpr bool operator==(const TrackHit&, const TrackHit&) noexcept = default;
};

} // namespace rocks::ui
