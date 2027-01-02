#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <PlantGraph/Growth/PlantAgeSenescenceSettings.h>
#include <PlantGraph/Growth/PlantAuxinSettings.h>
#include <PlantGraph/Growth/PlantBifurcationSettings.h>
#include <PlantGraph/Growth/PlantDirectionalSettings.h>
#include <PlantGraph/Growth/PlantFoliageSettings.h>
#include <PlantGraph/Growth/PlantGrowthGravitySettings.h>
#include <PlantGraph/Growth/PlantGrowthSettings.h>
#include <PlantGraph/Growth/PlantLightSenescenceSettings.h>
#include <PlantGraph/Growth/PlantPhototropismSettings.h>
#include <PlantGraph/Growth/PlantPhyllotaxySettings.h>

namespace rocks::plant {

// Grower 노드의 설정이다(Docs/Design/Foliage 16.7절 — UE FPVGrowerParams).
ROCKS_STRUCT()
struct ROCKS_PLANTGRAPH_API PlantGrowerSettings {
    ROCKS_GENERATED_BODY()

    explicit PlantGrowerSettings(Allocator& allocator) noexcept : growth(allocator) {
    }

    bool HasDefaultCurves() const noexcept {
        return growth.HasDefaultCurves();
    }

    // other의 값을 모두 복사한다. 곡선은 이 값의 allocator로 새로 만든다. 오류: 할당 실패.
    Result<void> TryCopyFrom(const PlantGrowerSettings& other) noexcept;

    // 세대의 묶음이다. 1은 줄기다. "줄기와 같게"를 따른다.
    const PlantPhyllotaxySettings& PhyllotaxyOf(int32 generation) const noexcept {
        return generation > 1 && !isBranchPhyllotaxySame ? branchPhyllotaxy : trunkPhyllotaxy;
    }

    const PlantPhyllotaxySettings& PhyllotaxyOfLeaves() const noexcept {
        return isLeafPhyllotaxySame ? PhyllotaxyOf(2) : leafPhyllotaxy;
    }

    const PlantBifurcationSettings& BifurcationOf(int32 generation) const noexcept {
        return generation > 1 ? branchBifurcation : trunkBifurcation;
    }

    const PlantAuxinSettings& AuxinOf(int32 generation) const noexcept {
        return generation > 1 && !isBranchAuxinSame ? branchAuxin : trunkAuxin;
    }

    const PlantPhototropismSettings& PhototropismOf(int32 generation) const noexcept {
        return generation > 1 && !isBranchPhototropismSame ? branchPhototropism : trunkPhototropism;
    }

    const PlantDirectionalSettings& DirectionalOf(int32 generation) const noexcept {
        return generation > 1 && !isBranchDirectionalSame ? branchDirectional : trunkDirectional;
    }

    // 리플렉션 검증 hook이다. 오류: 비유한 값이나 범위를 벗어난 값 InvalidArgument.
    static Result<void> Validate(const PlantGrowerSettings& settings) noexcept;

    ROCKS_PROPERTY(Edit, Category = "Grower", Min = 1, Max = 200, SliderMax = 50,
                   Help = "Number of years to grow.")
    int32 growthCycles = 1;
    ROCKS_PROPERTY(Edit, Category = "Grower",
                   Help = "The same seed value always grows the same plant.")
    int32 randomSeed = 7023;
    ROCKS_PROPERTY(Edit, Category = "Growth", Help = "Length, radius, and which buds grow.")
    PlantGrowthSettings growth;
    ROCKS_PROPERTY(Edit, Category = "Phyllotaxy", Help = "How buds are placed on the trunk.")
    PlantPhyllotaxySettings trunkPhyllotaxy;
    ROCKS_PROPERTY(Edit, Category = "Phyllotaxy", Help = "Branches use the values of the trunk.")
    bool isBranchPhyllotaxySame = true;
    ROCKS_PROPERTY(Edit, Category = "Phyllotaxy", EnableIf = "!isBranchPhyllotaxySame",
                   Help = "How buds are placed on branches.")
    PlantPhyllotaxySettings branchPhyllotaxy;
    ROCKS_PROPERTY(Edit, Category = "Phyllotaxy", Help = "Leaves use the values of the branches.")
    bool isLeafPhyllotaxySame = true;
    ROCKS_PROPERTY(Edit, Category = "Phyllotaxy", EnableIf = "!isLeafPhyllotaxySame",
                   Help = "How leaves are placed.")
    PlantPhyllotaxySettings leafPhyllotaxy;
    ROCKS_PROPERTY(Edit, Category = "Bifurcation", Help = "Splitting tips on the trunk.")
    PlantBifurcationSettings trunkBifurcation;
    ROCKS_PROPERTY(Edit, Category = "Bifurcation", Help = "Splitting tips on branches.")
    PlantBifurcationSettings branchBifurcation;
    ROCKS_PROPERTY(Edit, Category = "Auxin", Help = "Suppressed buds on the trunk.")
    PlantAuxinSettings trunkAuxin;
    ROCKS_PROPERTY(Edit, Category = "Auxin", Help = "Branches use the values of the trunk.")
    bool isBranchAuxinSame = true;
    ROCKS_PROPERTY(Edit, Category = "Auxin", EnableIf = "!isBranchAuxinSame",
                   Help = "Suppressed buds on branches.")
    PlantAuxinSettings branchAuxin;
    ROCKS_PROPERTY(Edit, Category = "Phototropism", Help = "Growth toward the light on the trunk.")
    PlantPhototropismSettings trunkPhototropism;
    ROCKS_PROPERTY(Edit, Category = "Phototropism", Help = "Branches use the values of the trunk.")
    bool isBranchPhototropismSame = true;
    ROCKS_PROPERTY(Edit, Category = "Phototropism", EnableIf = "!isBranchPhototropismSame",
                   Help = "Growth toward the light on branches.")
    PlantPhototropismSettings branchPhototropism;
    ROCKS_PROPERTY(Edit, Category = "Directional", Help = "Random directions on the trunk.")
    PlantDirectionalSettings trunkDirectional;
    ROCKS_PROPERTY(Edit, Category = "Directional", Help = "Branches use the values of the trunk.")
    bool isBranchDirectionalSame = true;
    ROCKS_PROPERTY(Edit, Category = "Directional", EnableIf = "!isBranchDirectionalSame",
                   Help = "Random directions on branches.")
    PlantDirectionalSettings branchDirectional;
    ROCKS_PROPERTY(Edit, Category = "Gravity", Help = "Weight and breaking.")
    PlantGrowthGravitySettings gravity;
    ROCKS_PROPERTY(Edit, Category = "Foliage", Help = "Leaves that shade and weigh on the plant.")
    PlantFoliageSettings foliage;
    ROCKS_PROPERTY(Edit, Category = "Senescence",
                   Help = "Old and shaded branches stop growing and fall.")
    bool isSenescent = true;
    ROCKS_PROPERTY(Edit, Category = "Senescence", EnableIf = "isSenescent", Help = "Old branches.")
    PlantAgeSenescenceSettings ageSenescence;
    ROCKS_PROPERTY(Edit, Category = "Senescence", EnableIf = "isSenescent",
                   Help = "Shaded branches.")
    PlantLightSenescenceSettings lightSenescence;
};

} // namespace rocks::plant
