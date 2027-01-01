#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector3.h>

// 점 하나의 성장 자료다(Docs/Design/Foliage 15.2절 — UE FPVBud의 값들). 성장이 만들고, 잎 배치와
// 일부 고치기 노드가 읽는다. 메시나 그림에서 뽑은 뼈대에는 없다.
namespace rocks::plant {

// 모두 단위 벡터다(월드).
struct PlantBudDirections {
    // 끝눈이 자라는 쪽이다.
    Vec3 apical = Vec3(0.0f, 0.0f, 1.0f);
    // 곁눈이 나는 쪽이다.
    Vec3 axillary = Vec3(1.0f, 0.0f, 0.0f);
    // 가장 밝은 쪽과 그다음으로 밝은 쪽이다. 뼈대를 돌려도 돌지 않는다.
    Vec3 lightOptimal = Vec3(0.0f, 0.0f, 1.0f);
    Vec3 lightSuboptimal = Vec3(0.0f, 0.0f, 1.0f);
    Vec3 guide = Vec3(0.0f, 0.0f, 1.0f);
    Vec3 up = Vec3(0.0f, 1.0f, 0.0f);

    bool operator==(const PlantBudDirections& other) const noexcept = default;
};

struct PlantBudHormones {
    float apical = 0.0f;
    float axillary = 0.0f;
    float axillaryInhibition = 0.0f;
    float radical = 0.0f;
    // 줄기 끝에서 뿌리로 갈수록 쌓인다. 호르몬으로 잎을 놓는 노드가 읽는다.
    float ethylene = 0.0f;
    float cytokinin = 0.0f;

    bool operator==(const PlantBudHormones& other) const noexcept = default;
};

struct PlantBudLight {
    float available = 0.0f;
    float resource = 0.0f;
    // 가지 전체가 받은 빛이다.
    float branch = 0.0f;
    float collision = 0.0f;

    bool operator==(const PlantBudLight& other) const noexcept = default;
};

// 나이는 해의 수다.
struct PlantBudDevelopment {
    int32 generation = 0;
    int32 budAge = 0;
    int32 branchAge = 0;
    int32 ageSenescence = 0;
    int32 lightSenescence = 0;
    int32 relativeBudAge = 0;

    bool operator==(const PlantBudDevelopment& other) const noexcept = default;
};

struct PlantBudMeristem {
    float multiplier = 0.0f;
    float inactive = 0.0f;
    float daVinci = 0.0f;
    float parentDot = 0.0f;
    float degradation = 0.0f;

    bool operator==(const PlantBudMeristem& other) const noexcept = default;
};

struct PlantBudStatus {
    int32 numTriggered = 0;
    bool isApicalMeristem = false;
    bool isCodominant = false;
    bool isAxillary = false;
    bool isSeed = false;
    bool isDormant = false;
    bool isTriggered = false;
    bool isInactive = false;
    bool isBrokenTip = false;
    bool isBroken = false;

    bool operator==(const PlantBudStatus& other) const noexcept = default;
};

struct PlantBudGrowth {
    PlantBudDirections directions;
    PlantBudHormones hormones;
    PlantBudLight light;
    PlantBudDevelopment development;
    PlantBudMeristem meristem;
    PlantBudStatus status;
    // 씨앗의 굵기(cm)와, 가장 굵은 씨앗에 대한 비율이다.
    float seedRadius = 0.0f;
    float seedRadiusRatio = 0.0f;
    // 눈의 결정을 뽑는 계보의 키다(PlantRandom). 번호와 달리 다른 눈이 더 나거나 빠져도 같다.
    uint64 key = 0;

    bool operator==(const PlantBudGrowth& other) const noexcept = default;
};

} // namespace rocks::plant
