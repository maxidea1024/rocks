#pragma once

#include <Core/Math/Vector3.h>

// 렌더 정점 하나의 위치와 기저다(Docs/Design/ClothSimulation 14.2절 — UE 정점 셰이더의 skin
// 위치와 TangentToLocal). ApplyClothToRenderVertices의 입력(skin 결과)과 출력이 같은 형이다.
//
// 사용 예:
//   ClothRenderVertex vertex;
//   vertex.position = skinnedPosition;  // 컴포넌트 공간(cm)
//   vertex.tangentZ = skinnedNormal;
//
// 스레드: 값 타입이다(동기화 없음).
namespace rocks {

struct ClothRenderVertex {
    // 컴포넌트 공간 위치(cm)다.
    Vec3d position{};
    // 기저 세 축이다(UE TangentToLocal[0]·[1]·[2] — X는 tangent, Z는 법선). skin 결과로 넘길 때는
    // UE skin 기저와 같게 X·Z는 정규화하고 Y = normalize(Z × X × basisSign)로 만든다. 함수는 받은
    // 값을 그대로 섞으므로(다시 정규화하지 않는다) 다르게 만들면 부분 섞기 결과가 GPU와 달라진다.
    Vec3d tangentX{};
    Vec3d tangentY{};
    Vec3d tangentZ{};
    // 쿠킹 기저의 행렬식 부호(±1)다(UE LocalTangentZ.w). 천 기저의 Y = Z × X × 부호다.
    float basisSign = 1.0f;
};

} // namespace rocks
