#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Interval.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Material/MaterialBase.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Meta/Annotations.h>
#include <Object/SoftObjectRef.h>
#include <Terrain/Grass/TerrainGrassScaling.h>
#include <Terrain/Render/TerrainPerQualityFloat.h>
#include <World/Lights/LightingChannels.h>

namespace rocks {

// grass 종류 하나에 섞어 놓는 메시 하나의 설정이다(Docs/Design/Terrain 6.8.1절 — UE FGrassVariety,
// L/Classes/LandscapeGrassType.h:33–167). TerrainGrassType::varieties의 원소이고, variety마다 따로
// 인스턴스를 놓는다. 기본값은 UE 생성자와 같다(LandscapeGrass.cpp:1480).
//
// 품질 수준별 값의 수준은 콘솔 변수 묶음 quality.terrain이다.
//
// 사용 예:
//   TerrainGrassVariety blades(allocator);
//   (void)blades.grassMesh.TryAssign(bladeMeshId, StringView());
//   blades.grassDensity.defaultValue = 800.0f;                  // 10 m × 10 m에 800개
//   blades.scaleX = Interval<float>(0.8f, 1.3f);
ROCKS_STRUCT()
struct ROCKS_TERRAIN_API TerrainGrassVariety {
    ROCKS_GENERATED_BODY()

    // 밀도의 최댓값이다(UE UIMax·ClampMax).
    static constexpr float MaxGrassDensity = 1000.0f;
    // 거리의 최댓값(cm)이다(UE StartCullDistance·EndCullDistance ClampMax).
    static constexpr float MaxGrassCullDistance = 1000000.0f;
    // 고를 수 있는 가장 낮은 LOD 번호의 끝이다(UE MinLOD ClampMax).
    static constexpr int32 LastMinLod = 8;

    explicit TerrainGrassVariety(Allocator& allocator) noexcept;

    ROCKS_PROPERTY(Edit, Category = "Grass", Help = "Mesh placed by this variety.")
    SoftObjectRef<StaticMesh> grassMesh;

    // 메시의 재질 칸을 바꾼다(비운 칸은 메시의 것이다).
    ROCKS_PROPERTY(Edit, Category = "Grass",
                   Help =
                       "Material overrides of the mesh. An empty entry keeps the material of the "
                       "mesh.")
    Array<SoftObjectRef<MaterialBase>> overrideMaterials;

    // weight가 1인 곳의 10 m × 10 m당 인스턴스 수다.
    ROCKS_PROPERTY(Edit, Category = "Grass",
                   Help = "Instances per 10 square meters where the weight of the grass is 1.")
    TerrainPerQualityFloat grassDensity;

    // 켜면 흔든 격자에, 끄면 Halton 수열로 놓는다.
    ROCKS_PROPERTY(Edit, Category = "Grass",
                   Help = "Place the instances on a jittered grid. Off uses a Halton sequence, "
                          "which looks less regular at low density.")
    bool useGrid = true;

    // 격자 칸 안에서 흔드는 정도다. 0이면 칸 가운데다.
    ROCKS_PROPERTY(
        Edit, Category = "Grass", EnableIf = "useGrid", Min = 0, Max = 1,
        Help = "How far instances move inside their grid cell. 0 keeps them on the grid.")
    float placementJitter = 1.0f;

    // 흐려지기 시작하는 거리와 그리지 않는 거리(cm)다. 끝 거리 밖에는 인스턴스를 만들지도 않는다.
    ROCKS_PROPERTY(Edit, Category = "Grass",
                   Help = "Distance in centimeters where instances begin to fade out. The "
                          "material decides how it uses the per instance fade amount.")
    TerrainPerQualityFloat startCullDistance;

    ROCKS_PROPERTY(
        Edit, Category = "Grass",
        Help =
            "Distance in centimeters beyond which instances are not drawn. 0 creates no instances.")
    TerrainPerQualityFloat endCullDistance;

    // 그릴 가장 자세한 LOD다. -1은 메시의 설정이다.
    ROCKS_PROPERTY(Edit, Category = "Grass", DisplayName = "Min LOD", Min = -1, Max = 8,
                   Help = "Most detailed LOD to draw. -1 uses the setting of the mesh.")
    int32 minLod = -1;

    // 이 거리(cm) 밖의 인스턴스는 머티리얼이 정점을 옮기지 않는다(바람 등). 0이면 늘 옮긴다. 거리
    // 배율과 품질 수준은 곱하지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Grass", Min = 0, Units = "Centimeters",
                   Help = "Distance beyond which materials no longer move the vertices, for "
                          "example to sway in the wind. 0 always moves them.")
    int32 worldPositionOffsetDisableDistance = 0;

    // 이 범위 안의 weight에만 놓는다(최소는 넘어야 하고 최대는 같아도 된다).
    ROCKS_PROPERTY(Edit, Category = "Grass", Advanced,
                   Help = "Instances are placed only where the weight is above the minimum and not "
                          "above the maximum.")
    Interval<float> allowedDensityRange{0.0f, 1.0f};

    ROCKS_PROPERTY(Edit, Category = "Grass", Help = "How the scale of an instance is chosen.")
    TerrainGrassScaling scaling = TerrainGrassScaling::Uniform;

    ROCKS_PROPERTY(Edit, Category = "Grass", DisplayName = "Scale X",
                   Help =
                       "Range of the X scale. Uniform uses it for all axes and Lock XY for X and "
                       "Y.")
    Interval<float> scaleX{1.0f, 1.0f};

    ROCKS_PROPERTY(Edit, Category = "Grass", DisplayName = "Scale Y",
                   EnableIf = "scaling == TerrainGrassScaling::Free",
                   Help = "Range of the Y scale.")
    Interval<float> scaleY{1.0f, 1.0f};

    ROCKS_PROPERTY(Edit, Category = "Grass", DisplayName = "Scale Z",
                   EnableIf = "scaling != TerrainGrassScaling::Uniform",
                   Help = "Range of the Z scale.")
    Interval<float> scaleZ{1.0f, 1.0f};

    // weight가 낮은 가장자리에서 큰 인스턴스가 나오지 않게 한다: 배율을 고르는 난수에
    // clamp((weight − A) ÷ (1 − A), 0, 1)을 곱한다(A = maxScaleWeightAttenuation, 1이면 0).
    ROCKS_PROPERTY(Edit, Category = "Grass",
                   Help = "Lower the maximum scale where the weight is low.")
    bool weightAttenuatesMaxScale = false;

    ROCKS_PROPERTY(Edit, Category = "Grass", EnableIf = "weightAttenuatesMaxScale", Min = 0,
                   Max = 1,
                   Help = "Weight at or below which instances use the minimum scale. Weights from "
                          "here to 1 widen the range up to the maximum scale.")
    float maxScaleWeightAttenuation = 0.5f;

    // 위쪽 축 둘레로 마음대로 돌린다.
    ROCKS_PROPERTY(Edit, Category = "Grass", Help = "Turn instances randomly around their up axis.")
    bool randomRotation = true;

    // 위쪽 축을 지형 법선에 맞춘다. 끄면 똑바로 선다.
    ROCKS_PROPERTY(Edit, Category = "Grass",
                   Help = "Tilt instances to the terrain normal. Off keeps them upright.")
    bool alignToSurface = true;

    // 격자 배치에서 매끈한 법선 대신 지형 삼각형의 법선에 맞춘다. Halton 배치는 늘 삼각형 법선이다.
    ROCKS_PROPERTY(Edit, Category = "Grass", Advanced, EnableIf = "alignToSurface && useGrid",
                   Help = "Use the normal of the terrain triangle instead of a smoothed one. The "
                          "Halton placement always does.")
    bool alignToTriangleNormals = true;

    ROCKS_PROPERTY(Edit, Category = "Grass", Help = "Lighting channels of the instances.")
    LightingChannels lightingChannels{};

    ROCKS_PROPERTY(Edit, Category = "Grass", Help = "Whether the instances receive decals.")
    bool receivesDecals = true;

    ROCKS_PROPERTY(
        Edit, Category = "Grass",
        Help = "Whether the instances contribute to distance field lighting and shadows.")
    bool affectDistanceFieldLighting = false;

    ROCKS_PROPERTY(Edit, Category = "Grass", Help = "Whether the instances cast dynamic shadows.")
    bool castDynamicShadow = true;

    ROCKS_PROPERTY(Edit, Category = "Grass", Help = "Whether the instances cast contact shadows.")
    bool castContactShadow = true;

    // 값이 범위 안인지다: 밀도 [0, MaxGrassDensity], 거리 [0, MaxGrassCullDistance], minLod [-1,
    // LastMinLod], worldPositionOffsetDisableDistance 0 이상,
    // placementJitter·maxScaleWeightAttenuation·allowedDensityRange [0, 1], 구간의 순서와 유한함.
    // 배율은 0과 음수도 받는다(UE와 같다: 0은 보이지 않고 음수는 뒤집힌다). 고르지 않은 축의 배율은
    // 보지 않는다. 오류: 하나라도 어긋나면 InvalidArgument.
    Result<void> ValidateValues() const noexcept;
};

} // namespace rocks
