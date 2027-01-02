#pragma once

#include <AssetRuntime/Package.h>
#include <Base/Compiler.h>
#include <Base/Types.h>
#include <Collision/BodySettings.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Interval.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <CurveAssets/FloatCurveSource.h>
#include <Foliage/FoliageScaling.h>
#include <Foliage/FoliageVertexColorMasks.h>
#include <Meta/Annotations.h>
#include <Object/SoftObjectRef.h>
#include <Terrain/Layers/TerrainLayerInfo.h>
#include <World/Lights/LightingChannels.h>
#include <World/Primitives/NavigationGeometryExport.h>
#include <World/Primitives/PrimitiveTypes.h>
#include <World/SceneComponent.h>

namespace rocks {

// 식생 한 종류다(Docs/Design/Foliage 2.1절, 8.3절 — UE UFoliageType). 무엇을 놓는지는 파생이
// 정하고, 여기에는 놓은 것을 어떻게 그리고 부딪히게 하는지와 편집기가 어디에 놓을지가 있다. 레벨에
// 놓은 인스턴스는 이 에셋을 가리키기만 하므로, 그리는 값을 고치면 이미 놓은 것이 모두 바뀐다. 놓을
// 때 쓰는 값(에디터 전용)은 다시 적용할 때만 놓은 것에 듣는다. 기본값은 UE 생성자와
// 같다(InstancedFoliage.cpp).
//
// 사용 예:
//   if (auto valid = type.ValidateValues(); !valid) { /* 이 종류를 보이지 않는다 */ }
//
// 스레드: 에셋 객체 Registry의 소유 스레드(게임 스레드) 전용이다.
ROCKS_CLASS(Abstract)
class ROCKS_FOLIAGE_API FoliageType : public Asset {
    ROCKS_GENERATED_BODY()

public:
    // 가상 텍스처 칸의 수와 건너뛸 mip 수의 끝이다(PrimitiveComponent와 같다).
    static constexpr usize MaxVirtualTextures = 8;
    static constexpr int32 MaxVirtualTextureCullMips = 7;
    // custom depth stencil 값의 끝이다.
    static constexpr int32 MaxCustomDepthStencilValue = 255;
    // 놓을 때 쓰는 값의 끝이다(UE ClampMax와 같다). 밀도는 1,000 cm 정사각형의 수다.
    static constexpr float MaxDensity = 10000.0f;
    static constexpr float MaxDensityAdjustmentFactor = 1000.0f;
    static constexpr float MaxPlacementRadius = 100000.0f;
    static constexpr float MaxPlacementAngle = 359.0f;
    // 크기 구간의 가장 작은 값이다.
    static constexpr float MinPlacementScale = 0.001f;
    // proceduralScale의 한도다.
    static constexpr float MaxProceduralScale = 100.0f;
    // 평균 법선을 뽑는 자리 수의 끝이다. UE에는 끝이 없다. 붓이 멈추지 않게 둔다.
    static constexpr int32 MaxAverageNormalSamples = 1000;
    // 절차 배치에 쓰는 값의 끝이다(13.2절). UE에는 끝이 없어 큰 값을 넣으면 편집기가 멈춘다.
    static constexpr float MaxProceduralDistance = 10000.0f;
    static constexpr int32 MaxProceduralSteps = 100;
    static constexpr float MaxInitialSeedDensity = 1000.0f;
    static constexpr float MaxProceduralAge = 1.0e6f;

    // collisionProfileName을 넣다가 할당에 실패하면 이름이 빈다. 그때 ValidateValues가 거부한다.
    explicit FoliageType(Allocator& allocator) noexcept;

    ROCKS_PROPERTY(Edit, Category = "Instance Settings",
                   Help = "Whether the instances may move. Static instances are the cheapest.")
    ComponentMobility mobility = ComponentMobility::Static;

    // 흐려지기 시작하는 거리와 그리지 않는 거리(cm)다.
    ROCKS_PROPERTY(Edit, Category = "Instance Settings", Min = 0, Units = "Centimeters",
                   Help = "Distance where instances begin to fade out. Only materials that use the "
                          "per instance fade amount fade.")
    int32 startCullDistance = 0;
    ROCKS_PROPERTY(Edit, Category = "Instance Settings", Min = 0, Units = "Centimeters",
                   Help = "Distance beyond which instances are not drawn. 0 draws them at any "
                          "distance.")
    int32 endCullDistance = 0;

    ROCKS_PROPERTY(Edit, Category = "Instance Settings",
                   Help = "Whether the instances cast shadows.")
    bool castShadow = true;
    ROCKS_PROPERTY(Edit, Category = "Instance Settings", EnableIf = "castShadow",
                   Help = "Cast shadows from lights that are not baked.")
    bool castDynamicShadow = true;
    ROCKS_PROPERTY(Edit, Category = "Instance Settings", EnableIf = "castShadow",
                   DisplayName = "Contact Shadow", Help = "Cast screen-space contact shadows.")
    bool castContactShadow = true;
    // 끄면 구운 조명에서 빠진다: 가리지도, 빛을 되튀기지도, 둘레의 볼륨 라이트맵을 잘게 나누지도
    // 않는다. 밀도 배율에 따라 줄거나 로드할 때 버려질 수 있는 종류는 켜도 굽지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Instance Settings", EnableIf = "castShadow",
                   Help = "Cast shadows into baked lighting. Turn it off for small foliage, such "
                          "as grass, to bake faster. Only static foliage is baked, and only if "
                          "the game never removes some of it.")
    bool castStaticShadow = true;
    ROCKS_PROPERTY(Edit, Category = "Instance Settings",
                   EnableIf = "castShadow && (castDynamicShadow || castStaticShadow)",
                   DisplayName = "Shadow Two Sided",
                   Help = "Cast shadows from both faces of each triangle. Use it for leaves made "
                          "of single planes.")
    bool castShadowAsTwoSided = false;

    ROCKS_PROPERTY(Edit, Category = "Instance Settings",
                   Help = "Contribute to dynamic indirect lighting.")
    bool affectDynamicIndirectLighting = true;
    ROCKS_PROPERTY(Edit, Category = "Instance Settings",
                   Help = "Contribute to distance field lighting and shadows.")
    bool affectDistanceFieldLighting = false;
    ROCKS_PROPERTY(Edit, Category = "Instance Settings",
                   Help = "Whether the instances receive decals.")
    bool receivesDecals = false;
    ROCKS_PROPERTY(Edit, Category = "Instance Settings",
                   Help = "Visible in ray tracing effects and in path tracing.")
    bool visibleInRayTracing = true;
    ROCKS_PROPERTY(Edit, Category = "Instance Settings", Advanced,
                   Help = "Visible in reflection captures.")
    bool visibleInReflectionCaptures = true;

    // 끄면 바람처럼 머티리얼이 정점을 옮기는 것을 하지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Instance Settings",
                   Help = "Whether materials may move the vertices, for example to sway in the "
                          "wind. Turning it off is faster.")
    bool evaluateWorldPositionOffset = true;
    ROCKS_PROPERTY(Edit, Category = "Instance Settings", EnableIf = "evaluateWorldPositionOffset",
                   Min = 0, Units = "Centimeters",
                   Help = "Distance beyond which materials no longer move the vertices. 0 always "
                          "moves them.")
    int32 worldPositionOffsetDisableDistance = 0;

    ROCKS_PROPERTY(Edit, Category = "Instance Settings", Advanced,
                   Help = "Lighting channels of the instances.")
    LightingChannels lightingChannels{};
    ROCKS_PROPERTY(Edit, Category = "Instance Settings", Advanced,
                   DisplayName = "Render CustomDepth Pass",
                   Help = "Draw the instances into the custom depth buffer.")
    bool renderCustomDepth = false;
    ROCKS_PROPERTY(Edit, Category = "Instance Settings", Advanced, EnableIf = "renderCustomDepth",
                   Help = "Stencil bits written with custom depth.")
    RendererStencilMask customDepthStencilWriteMask = RendererStencilMask::Default;
    ROCKS_PROPERTY(Edit, Category = "Instance Settings", Advanced, EnableIf = "renderCustomDepth",
                   Min = 0, Max = 255, DisplayName = "CustomDepth Stencil Value",
                   Help = "Stencil value written with custom depth.")
    int32 customDepthStencilValue = 0;
    ROCKS_PROPERTY(Edit, Category = "Instance Settings", Advanced,
                   Help = "Sort order among translucent primitives. Higher values draw later.")
    int32 translucencySortPriority = 0;

    // 컴포넌트의 칸과 같은 타입이라 그대로 옮긴다. soft 참조이지만 이 에셋의 쿠킹 처리기가 늘 함께
    // 쿠킹한다(FoliageTypeCookProcessor).
    ROCKS_PROPERTY(Edit, Category = "Virtual Texture", MaxElements = 8,
                   DisplayName = "Draw In Virtual Textures",
                   Help = "Runtime virtual textures the instances draw into. A volume that uses "
                          "the same asset and covers the instances is needed.")
    Array<SoftObjectRef<Object>> virtualTextures;
    ROCKS_PROPERTY(Edit, Category = "Virtual Texture", Advanced, Min = 0, Max = 7,
                   DisplayName = "Virtual Texture Skip Mips",
                   Help = "Number of the lowest detail mips the instances are not drawn into.")
    int32 virtualTextureCullMips = 0;
    ROCKS_PROPERTY(Edit, Category = "Virtual Texture", DisplayName = "Draw In Main Pass",
                   Help = "Whether instances that draw into virtual textures are also drawn in the "
                          "main pass.")
    VirtualTextureMainPass virtualTextureMainPass = VirtualTextureMainPass::FromVirtualTexture;

    // 충돌이 켜졌거나 navigationGeometryExport가 Always인 종류는 밀도 배율을 따르지 않는다(8.7절).
    ROCKS_PROPERTY(Edit, Category = "Instance Settings|Collision",
                   DisplayName = "Collision Presets",
                   Help = "Collision profile of the instances. Foliage has no collision unless a "
                          "profile that blocks or overlaps is chosen.")
    String collisionProfileName;
    ROCKS_PROPERTY(Edit, Category = "Instance Settings|Collision", FlattenStruct)
    BodySettings bodySettings;
    ROCKS_PROPERTY(Edit, Advanced, Category = "Instance Settings|Collision",
                   DisplayName = "Navigable Geometry",
                   Help = "When the instances are part of the navigation mesh. Always also adds "
                          "foliage without collision, so that paths go around it.")
    rocks::NavigationGeometryExport navigationGeometryExport =
        rocks::NavigationGeometryExport::WhenCollidable;

    ROCKS_PROPERTY(Edit, Category = "Scalability",
                   Help =
                       "Whether foliage.density_scale removes some of the instances. Use it for "
                       "small foliage that does not matter to the game. Foliage with collision or "
                       "with Navigable Geometry set to Always is never removed.")
    bool enableDensityScaling = false;
    ROCKS_PROPERTY(Edit, Category = "Scalability",
                   Help = "Whether foliage.cull_distance_scale changes the cull distances.")
    bool enableCullDistanceScaling = false;
    ROCKS_PROPERTY(Edit, Category = "Scalability",
                   Help = "Whether games that turn on foliage.discard_on_load leave out this "
                          "foliage, including its collision.")
    bool enableDiscardOnLoad = false;

#if ROCKS_WITH_EDITOR_DATA
    // ---- 칠하기(9.3절). 여기서 끝까지는 놓을 때만 쓰고 게임에 실리지 않는다. ----
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Painting", Min = 0, Max = 10000,
                   DisplayName = "Density / 1Kuu",
                   Help = "Number of instances painted per 1000 x 1000 cm area.")
    float density = 100.0f;
    // 다시 적용할 때 밀도에 곱한다(9.8절).
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Painting", Min = 0, Max = 1000,
                   Help = "Values above 1 add instances and values below 1 remove instances.")
    float densityAdjustmentFactor = 1.0f;
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Painting", Min = 0, Max = 100000,
                   Units = "Centimeters", Help = "Smallest distance between two instances.")
    float radius = 0.0f;
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Painting",
                   DisplayName = "Override Single Instance Radius",
                   Help = "Use another distance when placing instances one at a time.")
    bool overrideSingleInstanceRadius = false;
    ROCKS_PROPERTY(
        EditorOnly, Edit, Category = "Painting", EnableIf = "overrideSingleInstanceRadius", Min = 0,
        Max = 100000, Units = "Centimeters",
        Help = "Smallest distance between two instances when placing them one at a time.")
    float singleInstanceRadius = 0.0f;
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Painting",
                   Help = "How the scale of the three axes is chosen.")
    FoliageScaling scaling = FoliageScaling::Uniform;
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Painting",
                   Help = "Range of the X scale. Uniform scaling uses it for every axis.")
    Interval<float> scaleX{1.0f, 1.0f};
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Painting",
                   ShowIf = "scaling != FoliageScaling::Uniform", Help = "Range of the Y scale.")
    Interval<float> scaleY{1.0f, 1.0f};
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Painting",
                   ShowIf = "scaling != FoliageScaling::Uniform", Help = "Range of the Z scale.")
    Interval<float> scaleZ{1.0f, 1.0f};
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Painting", Advanced,
                   Help = "Limits placement on static meshes to areas with certain vertex colors.")
    FoliageVertexColorMasks vertexColorMasks;

    // ---- 놓기 ----
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Placement", DisplayName = "Z Offset",
                   Help =
                       "Range of the distance in centimeters each instance is moved along its up "
                       "axis.")
    Interval<float> zOffset{0.0f, 0.0f};
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Placement",
                   Help = "Tilt instances to match the surface. Without Random Yaw the X axis "
                          "points down the slope.")
    bool alignToNormal = true;
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Placement",
                   Help = "Average the surface normal over the base of the instance. This traces "
                          "more rays.")
    bool averageNormal = false;
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Placement", EnableIf = "averageNormal",
                   Help = "Average only the normals of the component that was hit first.")
    bool averageNormalSingleComponent = true;
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Placement", Advanced, EnableIf = "averageNormal",
                   Min = 1, Max = 1000, Help = "Number of rays used to average the normal.")
    int32 averageNormalSampleCount = 10;
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Placement", EnableIf = "alignToNormal", Min = 0,
                   Max = 359, Units = "Degrees",
                   Help = "Largest angle instances are tilted. 0 does not limit the angle.")
    float alignMaxAngle = 0.0f;
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Placement",
                   Help = "Turn each instance around its up axis by a random angle.")
    bool randomYaw = true;
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Placement", Min = 0, Max = 359, Units = "Degrees",
                   Help = "Largest random angle instances are pitched away from vertical.")
    float randomPitchAngle = 0.0f;
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Placement",
                   Help = "Range of surface slopes in degrees that accept instances. 0 is flat "
                          "ground.")
    Interval<float> groundSlopeAngle{0.0f, 45.0f};
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Placement",
                   Help = "Range of world heights in centimeters that accept instances.")
    Interval<float> height{-262144.0f, 262144.0f};
    // UE는 layer의 이름을 적는다. 지형이 에셋으로 layer를 가리키므로 같게 한다. 빈 원소는 없는
    // 것으로 본다.
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Placement", Advanced,
                   DisplayName = "Inclusion Terrain Layers",
                   Help = "Terrain accepts instances only where one of these layers is painted. "
                          "Empty accepts every layer.")
    Array<SoftObjectRef<TerrainLayerInfo>> terrainLayers;
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Placement", Advanced, Min = 0, Max = 1,
                   DisplayName = "Minimum Inclusion Layer Weight",
                   Help = "Weight an inclusion layer needs to accept instances.")
    float minimumLayerWeight = 0.5f;
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Placement", Advanced,
                   Help = "Terrain rejects instances where one of these layers is painted.")
    Array<SoftObjectRef<TerrainLayerInfo>> exclusionTerrainLayers;
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Placement", Advanced, Min = 0, Max = 1,
                   Help = "Weight an exclusion layer needs to reject instances. 0 rejects wherever "
                          "the layer is painted at all.")
    float minimumExclusionLayerWeight = 0.0f;
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Placement", Advanced,
                   Help = "Reject instances that overlap the world or hang over an edge.")
    bool collisionWithWorld = false;
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Placement", Advanced,
                   EnableIf = "collisionWithWorld",
                   Help = "Scale of the bounds of the instance in the overlap check.")
    Vec3d collisionScale{0.9, 0.9, 0.9};

    // ---- 다시 적용(9.8절). 켠 항목만 이미 놓은 것에 다시 듣는다. ----
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Reapply",
                   Help = "Multiply the number of instances by Density Adjustment Factor.")
    bool reapplyDensity = false;
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Reapply",
                   Help = "Remove instances that are closer than Radius to another instance.")
    bool reapplyRadius = false;
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Reapply",
                   Help = "Tilt instances again to match the surface.")
    bool reapplyAlignToNormal = false;
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Reapply",
                   Help = "Add or remove the random yaw of instances.")
    bool reapplyRandomYaw = false;
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Reapply",
                   Help = "Choose the scale of instances again.")
    bool reapplyScaling = false;
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Reapply", EnableIf = "reapplyScaling",
                   DisplayName = "Reapply Scale X", Help = "Choose the X scale again.")
    bool reapplyScaleX = false;
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Reapply", EnableIf = "reapplyScaling",
                   DisplayName = "Reapply Scale Y", Help = "Choose the Y scale again.")
    bool reapplyScaleY = false;
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Reapply", EnableIf = "reapplyScaling",
                   DisplayName = "Reapply Scale Z", Help = "Choose the Z scale again.")
    bool reapplyScaleZ = false;
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Reapply",
                   Help = "Choose the random pitch of instances again.")
    bool reapplyRandomPitchAngle = false;
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Reapply",
                   Help = "Remove instances on slopes outside Ground Slope Angle.")
    bool reapplyGroundSlope = false;
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Reapply",
                   Help = "Remove instances outside Height.")
    bool reapplyHeight = false;
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Reapply",
                   Help = "Remove instances the terrain layers do not accept.")
    bool reapplyTerrainLayers = false;
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Reapply", DisplayName = "Reapply Z Offset",
                   Help = "Choose the Z offset of instances again.")
    bool reapplyZOffset = false;
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Reapply",
                   Help = "Remove instances that overlap the world or hang over an edge. Collision "
                          "With World must be on.")
    bool reapplyCollisionWithWorld = false;
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Reapply",
                   Help = "Remove instances the vertex color masks do not accept.")
    bool reapplyVertexColorMask = false;

    // ---- 절차 배치(13.2절). FoliageVolume이 숲을 퍼뜨릴 때만 쓴다. ----
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Procedural|Collision", Min = 0, Max = 10000,
                   Units = "Centimeters",
                   Help = "Radius other foliage may not grow in. It grows with the plant.")
    float collisionRadius = 100.0f;
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Procedural|Collision", Min = 0, Max = 10000,
                   Units = "Centimeters",
                   Help = "Radius of the shade. Foliage that cannot grow in shade may not grow in "
                          "it. It grows with the plant.")
    float shadeRadius = 100.0f;
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Procedural|Clustering", Min = 0, Max = 100,
                   Help = "Number of times the plants age and spread seeds.")
    int32 numSteps = 3;
    // UE처럼 제곱해서 쓴다.
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Procedural|Clustering", Min = 0, Max = 1000,
                   Help = "Density of the first seeds. The squared value is the number of seeds "
                          "per 10 m x 10 m.")
    float initialSeedDensity = 1.0f;
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Procedural|Clustering", Min = 0, Max = 10000,
                   Units = "Centimeters",
                   Help = "Average distance between a plant and its seeds, added to the distance "
                          "where the two would touch when grown.")
    float averageSpreadDistance = 50.0f;
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Procedural|Clustering", Min = 0, Max = 10000,
                   Units = "Centimeters",
                   Help = "How much the distance between a plant and its seeds varies.")
    float spreadVariance = 150.0f;
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Procedural|Clustering", Min = 0, Max = 100,
                   Help = "Number of seeds each plant spreads in a step.")
    int32 seedsPerStep = 3;
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Procedural|Clustering", Min = 0,
                   Help = "Chooses where the first seeds fall. Types with the same value start "
                          "close to each other.")
    int32 distributionSeed = 0;
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Procedural|Clustering", Min = 0, Max = 10000,
                   Units = "Centimeters",
                   Help = "Largest distance the first seeds are moved from the place the "
                          "distribution seed gives.")
    float maxInitialSeedOffset = 0.0f;
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Procedural|Growth",
                   Help = "Whether this type grows in the shade of other foliage.")
    bool canGrowInShade = false;
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Procedural|Growth", EnableIf = "canGrowInShade",
                   Help = "Whether the first seeds fall in the shade of the types that need light. "
                          "Those types are simulated first.")
    bool spawnsInShade = false;
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Procedural|Growth", Min = 0, Max = 1000000,
                   Help = "Seeds start with an age between 0 and this value.")
    float maxInitialAge = 0.0f;
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Procedural|Growth", Min = 0, Max = 1000000,
                   Help = "Age where a plant stops growing.")
    float maxAge = 10.0f;
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Procedural|Growth",
                   Help = "When two plants overlap, the one with the higher priority stays. With "
                          "equal priorities the older one stays.")
    float overlapPriority = 0.0f;
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Procedural|Growth",
                   Help = "Scale of a new plant and of a fully grown plant.")
    Interval<float> proceduralScale{1.0f, 3.0f};
    // 가로는 나이 ÷ maxAge, 세로는 proceduralScale 안의 자리다. 0–1로 자른다. 비면 직선이다.
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Procedural|Growth",
                   Help = "Scale over the age of the plant. 0 to 1 on both axes.")
    FloatCurveSource scaleCurve;
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Procedural|Falloff",
                   Help = "Whether fewer instances are placed away from the center of the volume.")
    bool useFalloffCurve = false;
    // 가로는 볼륨의 가운데에서의 거리(0–1), 세로는 남길 확률이다. 비면 1에서 0으로 가는 직선이다.
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Procedural|Falloff", EnableIf = "useFalloffCurve",
                   Help = "Chance to keep an instance over its distance from the center of the "
                          "volume. 0 to 1 on both axes.")
    FloatCurveSource falloffCurve;
#endif

    // 모든 값이 쓸 수 있는 범위인지다: 거리는 0 이상이고 끝 거리는 0이거나 시작 거리 이상, 가상
    // 텍스처는 MaxVirtualTextures 이하, stencil 값과 mip 수는 위 상수 안, enum은 아는 값, 충돌
    // 프로필 이름은 비지 않음. 충돌 프로필이 프로젝트에 있는지는 보지 않는다. 오류: 하나라도
    // 어긋나면 InvalidArgument.
    virtual Result<void> ValidateValues() const noexcept;

#if ROCKS_WITH_EDITOR_DATA
    // 놓을 때 쓰는 값이 모두 쓸 수 있는 범위인지다. ValidateValues와 나눈 까닭은, 이 값이 틀려도
    // 이미 놓은 것은 보여야 하기 때문이다. 칠하기는 이것이 실패한 종류를 놓지 않는다. 오류: 끝이
    // 뒤집히거나 유한하지 않은 구간, 위 상수를 벗어난 값, 모르는 scaling은 InvalidArgument.
    Result<void> ValidatePlacement() const noexcept;

    // 절차 배치의 값이 모두 쓸 수 있는 범위인지다. 칠하기는 보지 않는다. 커브는 보지 않는다. 오류:
    // 위 상수를 벗어나거나 유한하지 않은 값, 뒤집힌 배율 구간은 InvalidArgument.
    Result<void> ValidateProcedural() const noexcept;
#endif
};

} // namespace rocks
