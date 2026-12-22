#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Matrix4.h>
#include <IgnisCore/Backend/BakeWorkUnit.h>

namespace rocks::ignis {

// 정적 그림자 깊이 맵 단위 하나의 결과다(Docs/Design/Ignis 14.11.10절). 후처리가 레벨 조명 자료의
// StaticShadowDepthMap으로 옮긴다.
struct BakeDepthMapUnitData {
    explicit BakeDepthMapUnitData(Allocator& allocator) noexcept : depths(allocator) {
    }

    // rect가 맵의 크기다.
    BakeWorkUnit unit;
    // World(cm) → 맵 공간 행렬이다. directional은 xyz가 [0, 1]이고, spot은 xy를 w로 나누며 z는
    // 그대로 깊이다. point·rect는 단위 행렬이고 광원에서의 방향으로 찾는다.
    Mat4d worldToLight;
    // 칸마다의 깊이(half float bit, 0–1)다. 줄 순서이고 막는 것이 없으면 1이다.
    Array<uint16> depths;
};

} // namespace rocks::ignis
