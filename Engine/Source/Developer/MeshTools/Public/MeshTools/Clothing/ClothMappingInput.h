#pragma once

#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>

// 메시 대 메시 매핑의 입력이다(Docs/Design/ClothSimulation 8.6·8.7절 — UE
// ClothingMeshUtils::GenerateMeshToMeshVertData의 인자).
namespace rocks {

struct ClothMappingInput {
    // 대상 메시(매핑을 받는 쪽 — 렌더 섹션 정점이나 전환의 이 천 LOD)다. normals는 positions와 같은
    // 길이, tangents는 비거나(없으면 법선의 FindBestAxisVectors 첫 축) 같은 길이다. targetIndices는
    // 삼각형이고 범위 검증에만 쓴다(UE 인자 그대로 — 후보는 원천 삼각형에서 고른다).
    Span<const Vec3> targetPositions;
    Span<const Vec3> targetNormals;
    Span<const Vec3> targetTangents;
    Span<const uint32> targetIndices;

    // 원천 메시(sim 메시 — 위치·삼각형, 법선은 평균 법선을 계산한다)다.
    Span<const Vec3> sourcePositions;
    Span<const uint32> sourceIndices;

    // 원천 정점별 MaxDistance 값이다(비면 map 없음 — 비율 칸이 모두 0).
    Span<const float> maxDistances;

    bool smoothTransition = false;
    bool multipleInfluences = false;
    // 영향 다섯의 Kernel 반경이다(영향 하나면 쓰지 않는다).
    float kernelRadius = 0.0f;
};

} // namespace rocks
