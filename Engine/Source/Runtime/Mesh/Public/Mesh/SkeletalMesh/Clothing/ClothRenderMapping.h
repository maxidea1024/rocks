#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector4.h>
#include <Meta/Annotations.h>

// 한 메시 정점을 다른 메시 삼각형에 얹는 매핑이다(Docs/Design/ClothSimulation 2.6절·5.1절·7.2절, UE
// FMeshToMeshVertData — E/Public/SkeletalMeshTypes.h:94–131). 렌더 정점을 천 결과에 얹을 때(CX1b)와
// 천 LOD 전환(ClothingLod 전환 자료)에 쓴다.
namespace rocks {

// sourceIndices[3]이 이 값이면 시뮬레이션 없이 skin만 쓴다(UE "0xffff uses no simulation"). [3]은
// 표지가 아니라 천 ↔ skin 정적 비율(0 = 천만 … 0xFFFF = skin만 — smoothTransition, UE
// ClothingMeshUtils.cpp:1166–1187)이고, 0xFFFF인 칸의 앞 세 번호는 정해지지 않은 값이다.
ROCKS_CONSTANT inline constexpr uint16 ClothRenderMappingSkinOnly = 0xFFFF;

// 원본 삼각형 정점 번호 칸 수다(앞 셋이 삼각형, 넷째가 천 ↔ skin 비율).
ROCKS_CONSTANT inline constexpr uint32 ClothRenderMappingIndexSlots = 4;

// 세 Vec4는 (무게중심 좌표 셋, 법선 방향 거리)다 — 위치, 단위 법선 끝점, 단위 tangent 끝점. 실제
// 법선 = 법선 끝점 위치 − 위치다. weight는 여러 삼각형 영향의 가중 평균용이다.
//
// 스레드: 값 타입이다(동기화 없음).
ROCKS_STRUCT()
struct ClothRenderMapping {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() Vec4 positionBaryCoordsAndDist {};
    ROCKS_PROPERTY() Vec4 normalBaryCoordsAndDist {};
    ROCKS_PROPERTY() Vec4 tangentBaryCoordsAndDist {};
    ROCKS_PROPERTY() uint16 sourceIndices[ClothRenderMappingIndexSlots] = { 0, 0, 0, 0 };
    ROCKS_PROPERTY() float weight = 0.0f;
};

} // namespace rocks
