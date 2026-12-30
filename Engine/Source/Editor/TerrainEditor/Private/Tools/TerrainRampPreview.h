#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>

namespace rocks {

namespace editor {

class SceneViewElements;

} // namespace editor

// 경사로 도구의 그림이다(Docs/Design/Terrain 8.9.5절 — UE FLandscapeToolRamp::Render). 점마다 공을
// 그리고, 점이 둘이면 경사로의 테두리를 그린다.
//
// - 공: 세 축에 수직인 원 셋이다. 늘 보인다.
// - 바깥 두 변: 늘 보이는 점선이다.
// - 안쪽(높이가 온전히 바뀌는 부분) 사각형: 늘 보이는 점선과, 장면에 가려지는 실선이다.
//
// 사용 예:
//   const Vec3d points[] = {start, end};
//   auto drawn = TerrainRampPreview::Append({.frame = *target.Frame(), .points = points,
//                                            .selected = 1, .width = 2000.0, .sideFalloff = 0.4},
//                                           elements);
struct TerrainRampPreview {
    static constexpr int32 CircleSegments = 24;
    // 점선 한 칸의 길이(cm)다. 긴 변에서는 한 변이 MaxDashes를 넘지 않게 늘어난다.
    static constexpr double DashLength = 50.0;
    static constexpr int32 MaxDashes = 256;

    struct Desc {
        // 지형 정점 좌표에서 World로 가는 변환이다.
        Transform frame;
        // 점 하나나 둘이다(정점 좌표와 로컬 높이).
        Span<const Vec3d> points;
        // 고른 점의 번호다. 없으면 음수다.
        int32 selected = -1;
        // 경사로의 폭(cm)이다.
        double width = 0.0;
        // 폭 가운데 옆으로 이어지는 부분의 비율이다(0–1).
        double sideFalloff = 0.0;
    };

    // 점을 보이는 공의 반경(cm)이다. 폭을 따르고, 두 점이 가까우면 작아진다.
    static double BallRadius(const Transform& frame, Span<const Vec3d> points,
                             double width) noexcept;

    // 폭(cm)의 절반을 정점 수로 바꾼다. X scale이 0이면 0이다.
    static double HalfWidth(const Transform& frame, double width) noexcept;

    // 그림을 더한다. 점이 없으면 아무 일도 없다. 두 점의 XY가 같으면 공만 그린다. 오류: 할당 실패
    // OutOfMemory.
    static Result<void> Append(const Desc& desc, editor::SceneViewElements& elements) noexcept;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
