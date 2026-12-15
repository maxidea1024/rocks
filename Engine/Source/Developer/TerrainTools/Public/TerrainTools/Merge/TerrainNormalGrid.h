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
// - scale: 지형 Actor scale(UE LandscapeGridScale — X·Y는 quad 간격 cm, Z는 높이 배율).
//
// 평면은 법선 함수가 부르는 동안 살아 있어야 한다(빌려 쓴다).
struct TerrainNormalGrid {
    int32 width = 0;
    int32 height = 0;
    Span<const uint16> heights;
    Span<const uint8> valid;
    Vec3d scale = Vec3d(100.0, 100.0, 100.0);
};

} // namespace rocks
