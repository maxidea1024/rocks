#pragma once

namespace rocks::editor {

// 타임라인의 Timing 줄에 무엇을 보일지다(Docs/Design/AnimationComposition 13.16.10절). 번호는 모든
// 종류를 세므로 숨긴 것이 있어도 같다.
struct AnimationTimingOptions {
    bool showsSections = true;
    // 일반 이벤트의 시점과 구간의 시작이다.
    bool showsEvents = true;
    // 구간의 끝이다. 즉시 이벤트의 끝도 여기에 든다.
    bool showsEventEnds = true;
    // 즉시 이벤트의 시점과 구간의 시작이다.
    bool showsImmediateEvents = true;
    // 섹션과 이벤트의 줄에서 이름 앞에 번호를 붙인다.
    bool showsInTracks = false;

    bool operator==(const AnimationTimingOptions&) const noexcept = default;
};

} // namespace rocks::editor
