#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>

namespace rocks {

// 법선 계산의 입력 격자다(Docs/Design/Terrain 5.3절 4). component 경계 중복이 없는 지형 정점 격자의
// 사각형 한 조각이고, 행 우선(y 바깥, x 안)으로 width × height개를 둔다. 법선을 구할 정점 둘레 한
// 줄(이웃 정점)을 함께 넣어야 그 정점의 여섯 삼각형이 모두 들어간다.
//
// - heights: 병합 높이(16 bit).
// - valid: 정점마다 0이면 표본 없음(지형 밖·component 없는 칸 — UE component id 없음), 0이 아니면
//   있음. 비어 있으면 모두 있음이다.
// - scale: 지형 Actor scale(UE LandscapeGridScale — X·Y는 quad 간격 cm, Z는 높이 배율). 음수(뒤집힌
//   지형)도 받는다.
// - originX·originY: 격자 (0, 0) 정점의 지형 전체 정점 좌표(지형 첫 정점이 0). 위치 계산이 이
//   좌표를 쓰므로 같은 정점은 어느 조각에서 구해도 같은 값이다(5.3절 4 — component 경계 정점).
//
// 사용 예(component (2, 1), 63 quad, 둘레 한 줄 포함):
//   grid.originX = 2 * 63 - 1;  grid.originY = 1 * 63 - 1;
//   grid.width = 64 + 2;        grid.height = 64 + 2;
//
// 평면은 법선 함수가 부르는 동안 살아 있어야 한다(빌려 쓴다).
struct TerrainNormalGrid {
    int32 width = 0;
    int32 height = 0;
    int32 originX = 0;
    int32 originY = 0;
    Span<const uint16> heights;
    Span<const uint8> valid;
    Vec3d scale = Vec3d(100.0, 100.0, 100.0);
};

} // namespace rocks
