#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector3.h>

namespace rocks {

// 환경 convex 캐시의 면 하나다(UE 쿠킹 FConvex의 평면 TPlaneConcrete<FRealSingle>와 면 정점 번호 —
// Docs/Design/ClothSimulation 11.7.7절). 값은 body 컴포넌트 공간(scale 전 cm, 원소 transform을
// 구운 뒤)의 float다.
struct ClothEnvironmentConvexFace {
    // 평면 위의 점이다(UE TPlaneConcrete::X).
    Vec3 point{0.0f, 0.0f, 0.0f};
    // 바깥 단위 법선이다(UE TPlaneConcrete::Normal).
    Vec3 normal{0.0f, 0.0f, 1.0f};
    // 이 면의 정점 번호 구간이다(ClothEnvironmentConvex::faceIndices 칸).
    uint32 firstIndex = 0;
    uint32 indexCount = 0;
};

} // namespace rocks
