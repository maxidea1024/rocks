#pragma once

#include <Core/Math/Vector3.h>

namespace rocks::ignis {

// 경로가 닿은 표면 위 한 점이다(Docs/Design/Ignis 14.10.9절). 법선은 광선이 온 쪽을 향한다(양면
// 표면의 뒷면이면 뒤집은 값).
struct BakeSurfacePoint {
    // 무게중심 좌표로 정점을 섞은 위치다(장면 원점 기준 cm).
    Vec3 position;
    Vec3 geometricNormal;
    // 정점 법선을 보간하고 법선 맵을 적용한 단위 벡터다.
    Vec3 shadingNormal;
    // 휘도를 1 이하로 줄인 반사율이다. BakeSurfaceView::Baked면 두
    // diffuseBoost(인스턴스·머티리얼)를 곱한 값이다.
    Vec3 albedo;
    // 발광이다. BakeSurfaceView::Baked면 두 emissiveBoost를 곱하고, useEmissiveForStaticLighting이
    // 꺼졌으면 0이다.
    Vec3 emissive;
    // 한면 표면의 뒷면이다. 경로가 여기서 끝나고 나머지 칸은 쓰지 않는다(결정 IGD74).
    bool isInvalidBackface = false;
};

} // namespace rocks::ignis
