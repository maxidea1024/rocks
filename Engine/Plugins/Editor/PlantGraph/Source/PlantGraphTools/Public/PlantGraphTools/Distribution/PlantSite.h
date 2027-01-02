#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector3.h>
#include <PlantGraph/Distribution/PlantConditionValues.h>

namespace rocks::plant {

// 가지에 잎이나 접붙일 나무를 놓을 자리 하나다(Docs/Design/Foliage 17.13절).
struct PlantSite {
    Vec3 position;
    // 놓은 것이 뻗는 쪽과 정면이다. 단위 벡터이고, 서로 수직이 아닐 수 있다.
    Vec3 aim = Vec3(0.0f, 0.0f, 1.0f);
    Vec3 face = Vec3(0.0f, 1.0f, 0.0f);
    float scale = 1.0f;
    // 가지, 가지에서 바로 앞 점의 차례, 다음 점까지의 비율이다.
    uint32 branch = 0;
    uint32 segment = 0;
    float fraction = 0.0f;
    float lengthFromRoot = 0.0f;
    // 가지 안에서 이 자리를 뽑은 번호다. 난수는 가지의 키와 이것으로 뽑는다.
    uint32 index = 0;
    // 이 자리의 조건이다. 켠 조건만 잰다.
    PlantConditionValues conditions;
};

} // namespace rocks::plant
