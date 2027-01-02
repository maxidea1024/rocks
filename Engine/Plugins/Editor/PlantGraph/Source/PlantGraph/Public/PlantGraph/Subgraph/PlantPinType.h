#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks::plant {

// 식물 그래프의 핀이 나르는 값의 형식이다(Docs/Design/Foliage 15.4절). 값은 도메인 핀 타입 표의
// 색인이고 Graph Input과 Graph Output 노드의 설정에
// 저장된다. 더할 때는 끝에 더하고 PlantGraphTools의 PlantPinTypeCount와 PlantGraphSchema.cpp의 이름
// 표를 함께 고친다.
ROCKS_ENUM()
enum class PlantPinType : uint8 {
    // 식물이 자랄 자리들이다(PlantSeeds).
    Seeds,
    // 나무의 점과 가지다(PlantSkeleton).
    Skeleton,
    // 아래는 Grower에 거는 설정 묶음이다(PlantGrowthLayer — 16.7절).
    Growth,
    Phyllotaxy,
    Bifurcation,
    Auxin,
    Phototropism,
    Directional,
    Gravity,
    Foliage,
    AgeSenescence,
    LightSenescence,
    // 메시가 된 나무다(PlantBody — 17장).
    Mesh,
    // 아래는 Mesh Builder에 거는 설정 묶음이다(PlantBodyLayer — 17.3절).
    MeshDetails,
    BranchRadius,
    SkeletonShaping,
    // 놓을 메시의 목록이다(PlantPalette — 17.11절).
    FoliagePalette,
    // 아래는 가지에 놓는 노드에 거는 설정 묶음이다(PlantDistributionLayer — 17.12절).
    ParametricDistribution,
    HormoneDistribution,
    DistributionOrientation,
    DistributionConditions,
    // 붙일 작은 나무의 목록이다(PlantGraftPalette — 17.17절).
    GraftPalette,
    // 아래도 Mesh Builder에 거는 설정 묶음이다(PlantBodyLayer — 20장).
    PlantProfile,
    ProfileDetails,
    Displacement,
    BarkSheet
};

} // namespace rocks::plant
