#pragma once

namespace rocks::navigation {

// navmesh 하나를 그리는 방식이다(Docs/Design/Navigation 9.5절). 기본값은 CVar의 기본값이다.
struct NavDebugDrawOptions {
    bool polygons = true;
    bool boundaries = true;
    bool links = true;
    bool failedLinks = false;
    bool polygonEdges = false;
    bool triangleEdges = false;
    bool tileBounds = false;
    // 기본 filter가 지나지 못하는 다각형과 link를 검게 그린다.
    bool forbidden = false;
    // tile을 지은 시간을 area 색 대신 다섯 단계 색으로 칠한다.
    bool buildTimes = false;
    // 모든 점을 올리는 높이(cm)다. 0이 아니면 agent 반경의 1/10을 더한다.
    double offset = 10.0;
    // 선을 그리는 수평 거리(cm)다. 두 끝이 모두 안이어야 그린다.
    double distance = 5000.0;
    // 면을 그리는 수평 거리(cm)다. 0이면 모두 그린다.
    double fillDistance = 20000.0;
};

} // namespace rocks::navigation
