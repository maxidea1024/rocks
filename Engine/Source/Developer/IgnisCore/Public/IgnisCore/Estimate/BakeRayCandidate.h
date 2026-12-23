#pragma once

#include <Base/Types.h>

namespace rocks::ignis {

// 광선과 삼각형의 교차 후보 하나다. 질의 구현(Embree filter, 시험용 전수 교차)이 만든다.
struct BakeRayCandidate {
    float distance = 0.0f;
    // BakeScene::instances 번호와 그 메시의 삼각형 번호다.
    uint32 instance = 0;
    uint32 triangle = 0;
    // 둘째·셋째 정점의 몫이다.
    float weightB = 0.0f;
    float weightC = 0.0f;
};

// 후보의 순서다: 거리, 인스턴스, 삼각형. 거리가 같은 후보의 앞뒤가 BVH 모양과 관계없이 정해진다.
constexpr bool BakeRayCandidateLess(const BakeRayCandidate& a, const BakeRayCandidate& b) noexcept {
    if (a.distance != b.distance) {
        return a.distance < b.distance;
    }

    if (a.instance != b.instance) {
        return a.instance < b.instance;
    }

    return a.triangle < b.triangle;
}

} // namespace rocks::ignis
