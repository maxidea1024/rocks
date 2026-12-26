#pragma once

namespace rocks {

// 경로 추종이 도착을 판정하는 값이다(UE DebugReachTest — Docs/Design/AiRuntime 15.2절). 진단에
// 쓴다. PathFollowingComponent::ReachTest가 돌려준다.
struct PathFollowingReachTest {
    // agent에서 목표까지의 방향과 지금 구간의 방향이 얼마나 같은지다. 음수면 목표를 지나쳤다.
    double dot = 0.0;
    // 목표까지의 수평 거리(cm)다.
    double distance = 0.0;
    // 목표까지의 높이 차(cm)다.
    double height = 0.0;
    bool hasPassed = false;
    // 거리와 높이가 도착으로 볼 만큼 가깝지 않다.
    bool isTooFar = false;
    bool isHeightTooFar = false;
};

} // namespace rocks
