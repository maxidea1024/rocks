#pragma once

#include <Base/Types.h>
#include <IgnisCore/Estimate/BakeRayHit.h>

namespace rocks::ignis {

// 하늘 광선이 닿은 sky 재질의 자리다(Docs/Design/Ignis 14.14.2절). 값은 추출이 재질을 평가해
// 정한다.
struct BakeSkyBackdrop {
    bool IsHit() const noexcept {
        return instance != BakeNoHit;
    }

    uint32 instance = BakeNoHit;
    uint32 triangle = 0;
    // BakeScene::materialCombos 번호다.
    uint32 materialCombo = 0;
    float weightB = 0.0f;
    float weightC = 0.0f;
    // 삼각형의 앞면에 닿았는지다(인스턴스 행렬식의 부호까지 본 것).
    bool isFront = true;
};

} // namespace rocks::ignis
