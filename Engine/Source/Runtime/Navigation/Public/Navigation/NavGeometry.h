#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>

namespace rocks {

// navmesh를 지을 월드 삼각형이다(Docs/Design/Navigation 4.2절 NV1b — Rocks 월드 좌표 cm). indices는
// 세 개씩 삼각형이고 감김은 대수적 cross(v1 − v0, v2 − v0)가 걸을 면의 바깥(바닥이면 +Z)을 향한다
// (1.3절 — 반대 감김은 아래를 향한 면이라 걸을 수 없다). 배열은 Navigation 모듈 할당기를 쓴다.
//
// 사용 예(바닥 사각형 — 위에서 보아 반시계):
//   NavGeometry floor;
//   floor.AddTriangle({-500, -500, 0}, {500, -500, 0}, {500, 500, 0});
//   floor.AddTriangle({-500, -500, 0}, {500, 500, 0}, {-500, 500, 0});
struct ROCKS_NAVIGATION_API NavGeometry {
    NavGeometry() noexcept;

    Array<Vec3d> vertices;
    Array<uint32> indices;

    // 꼭짓점 셋과 삼각형 하나를 더한다(꼭짓점은 나누지 않는다). 실패(OutOfMemory·Overflow —
    // 꼭짓점 수가 uint32를 넘음)면 배열은 그대로다.
    Result<void> AddTriangle(const Vec3d& a, const Vec3d& b, const Vec3d& c) noexcept;

    usize TriangleCount() const noexcept {
        return indices.Size() / 3;
    }
};

} // namespace rocks
