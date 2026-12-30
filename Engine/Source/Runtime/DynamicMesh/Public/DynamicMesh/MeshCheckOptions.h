#pragma once

namespace rocks {

// CheckMesh가 허용하는 모양이다. 기본은 DynamicMesh가 허용하는 것과 같다.
struct MeshCheckOptions {
    // 이어지지 않은 부채꼴 둘이 정점 하나를 나눠 쓴다.
    bool allowBowties = true;
    // 이웃한 두 삼각형의 도는 방향이 다르다.
    bool allowOppositeOrientation = true;
};

} // namespace rocks
