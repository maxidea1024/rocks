#pragma once

#include <Core/Math/Vector3.h>
#include <Core/Math/Vector4.h>

namespace rocks {

// UE GetPointBaryAndDistWithNormals다(Docs/Design/ClothSimulation 8.6절). 꼭짓점 법선 방향으로
// 늘린 삼각형 위에서 point의 무게중심 좌표(xyz)와 법선 거리(w)를 구한다. 풀이가 없으면 평면에
// 투영한 좌표다. 좌표는 삼각형 밖이면 0보다 작거나 1보다 클 수 있다. 입력은 유한해야 하고, 넓이가
// 0인 삼각형은 좌표가 모두 0일 수 있다.
//
// 사용 예:
//   const Vec4 bary = ClothBaryAndDistWithNormals(a, b, c, na, nb, nc, point);
Vec4 ClothBaryAndDistWithNormals(const Vec3& a, const Vec3& b, const Vec3& c, const Vec3& inputNa,
                                 const Vec3& inputNb, const Vec3& inputNc,
                                 const Vec3& point) noexcept;

} // namespace rocks
