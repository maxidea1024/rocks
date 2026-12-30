#pragma once

namespace rocks::navigation {

// navmesh 하나에 붙이는 글자다(Docs/Design/Navigation 9.7절). 기본은 모두 꺼짐이다.
struct NavDebugLabelOptions {
    // tile 좌표다.
    bool tiles = false;
    // tile을 지은 시간이다.
    bool buildTimes = false;
    // 다각형의 tile 번호와 다각형 번호, 비용, flag, area 번호다.
    bool polygonIndices = false;
    bool polygonCosts = false;
    bool polygonFlags = false;
    bool polygonAreas = false;

    bool WantsPolygons() const noexcept {
        return polygonIndices || polygonCosts || polygonFlags || polygonAreas;
    }

    bool IsEmpty() const noexcept {
        return !tiles && !buildTimes && !WantsPolygons();
    }
};

} // namespace rocks::navigation
