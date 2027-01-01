#pragma once

#include <Base/Compiler.h>
#include <Collision/BodyCollisionDefaults.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/OrderedMap.h>
#include <Core/Containers/Span.h>
#include <Core/Guid.h>
#include <Core/Math/Color.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector3.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Material/MaterialBase.h>
#include <Meta/Annotations.h>
#include <Object/AssetId.h>
#include <Object/EditChange.h>
#include <Object/ObjectRefs.h>
#include <Object/SoftObjectRef.h>
#include <Object/SubobjectDefaultsContext.h>
#include <PhysicsAssets/PhysicalMaterial.h>
#include <Terrain/Actors/TerrainSharedCollisionSettings.h>
#include <Terrain/Actors/TerrainSharedRenderSettings.h>
#include <Terrain/Actors/TerrainTargetLayerSettings.h>
#include <Terrain/Grass/TerrainGrassTypeOverride.h>
#include <Terrain/Polyte/TerrainPolyteGroup.h>
#include <Terrain/Query/TerrainHeightfieldSource.h>
#include <Terrain/Render/TerrainLodInput.h>
#include <Terrain/Render/TerrainMaterialParameterValue.h>
#include <Terrain/Render/TerrainPendingRenderData.h>
#include <Terrain/Render/TerrainPerLodMaterial.h>
#include <Terrain/Render/TerrainPerQualityFloat.h>
#include <Terrain/Render/TerrainRenderDataAssignment.h>
#include <Terrain/Render/TerrainWeightmapsAssignment.h>
#include <Terrain/TerrainSizing.h>
#include <World/Actor.h>
#include <World/Lights/LightingChannels.h>
#include <World/Primitives/PrimitiveTypes.h>
#include <World/SceneComponent.h>

namespace rocks {

class NativeEditDataReader;
class NativeEditDataWriter;
class Terrain;
class TerrainRegion;

// 지형 Actor의 공통 바탕이다(Docs/Design/Terrain 2.2절·2.5절, TN2b 세부 — UE ALandscapeProxy,
// L/Classes/LandscapeProxy.h). 주인 Terrain과 격자 한 칸 TerrainRegion이 이것을 잇는다. 선언 root
// SceneComponent 아래 TerrainComponent들이 sectionBase 차이만큼 놓인다.
//
// 공유 속성(2.5절)은 상속(주인 값을 region이 그대로 받는다)과 덮어쓰기 가능(region이 바꿀 수
// 있다)으로 나뉜다. 그 테이블과 region 복사는 TerrainSharedProperties(TN2b2)가 갖는다. 아직 들이지
// 않은 2.5절 값(grass 쿠킹 빼기)은 쓰는 단계가 더한다. 충돌 값은
// TN3(4.6절)이다: bodyCollision·generateOverlapEvents와 내비 값 둘(usedForNavigation·
// fillCollisionUnderTerrainForNavmesh)은 충돌 component에 그대로 들어가고(렌더 값과
// 같은 때), defaultPhysicalMaterial·collisionMipLevel·simpleCollisionMipLevel은 병합이 충돌
// 데이터를 만들 때 읽는다.
//
// component 목록은 따로 두지 않는다 — Actor의 소유 component 목록에서 TerrainComponent만 고른다
// (TerrainComponents). 그림자·조명·holdout·custom depth·조명 채널·최대 그리기 거리 값은
// component에 그대로 들어간다(에디터 데이터 빌드에서 등록 때와, 이 Actor를 편집·편집 취소하거나
// undo·redo한 뒤 — UE UpdatedSharedPropertiesFromActor). root는 UE처럼 Mobility Static이다(UE의
// root scale (128, 128, 256)은 옛 기본이라 들이지 않는다 — scale 1).
//
// 사용 예(component는 Actor 초기화 전에 더한다 — 초기화된 Actor에는 AddComponent가 실패한다):
//   auto terrain = world.SpawnActorDeferred<Terrain>();
//   auto component = world.AddComponent<TerrainComponent>(terrain.Value());
//   (void)world.FinishSpawning(terrain.Value()); // 등록이 component를 root에 붙인다
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(Abstract)
class ROCKS_TERRAIN_API TerrainProxy : public Actor {
    ROCKS_GENERATED_BODY()

public:
    explicit TerrainProxy(Allocator& allocator) noexcept;
    ~TerrainProxy() noexcept override;

    // 같은 지형의 모든 proxy가 공유하는 식별자다(UE LandscapeGuid — 상속).
    ROCKS_PROPERTY()
    Guid terrainGuid;

    // 지형 quad 좌표에서 이 Actor 원점이다(UE SectionBase — 공유 속성 아님, 주인은 보통 (0, 0)).
    ROCKS_PROPERTY()
    IntVec2 sectionBase{};

    // component 크기다(UE ComponentSizeQuads·SubsectionSizeQuads·NumSubsections — 상속,
    // TerrainSizing 규칙).
    ROCKS_PROPERTY()
    int32 componentSizeQuads = TerrainSizing::DefaultComponentSizeQuads;

    ROCKS_PROPERTY()
    int32 subsectionSizeQuads = TerrainSizing::DefaultSubsectionSizeQuads;

    ROCKS_PROPERTY()
    int32 numSubsections = TerrainSizing::DefaultNumSubsections;

    // 쓸 수 있는 가장 낮은 LOD다(UE MaxLODLevel — −1은 제한 없음, 상속).
    ROCKS_PROPERTY(Edit, Category = "LOD", DisplayName = "Max LOD Level",
                   Help = "Max LOD level to use when rendering, -1 means the max available.")
    int32 maxLodLevel = -1;

    // LOD 0을 쓰는 화면 크기다(UE LOD0ScreenSize, 0.1–10 — 상속).
    ROCKS_PROPERTY(Edit, Category = "LOD Distribution", DisplayName = "LOD 0 Screen Size",
                   EnableIf = "!useScalableLodSettings", Min = 0.1, Max = 10,
                   Help = "The screen size for the first LOD to use.")
    float lod0ScreenSize = 0.5f;

    // LOD 0의 거리 배율이다(UE LOD0DistributionSetting, 1–10 — 상속).
    ROCKS_PROPERTY(Edit, Category = "LOD Distribution", DisplayName = "LOD 0",
                   EnableIf = "!useScalableLodSettings", Min = 1, Max = 10,
                   Help = "Specifies the LOD 0 distribution.")
    float lod0DistributionSetting = 1.25f;

    // 나머지 LOD의 거리 배율이다(UE LODDistributionSetting, 1–10 — 상속).
    ROCKS_PROPERTY(Edit, Category = "LOD Distribution", DisplayName = "Other LODs",
                   EnableIf = "!useScalableLodSettings", Min = 1, Max = 10,
                   Help = "Specifies the distribution for the other LODs.")
    float lodDistributionSetting = 3.0f;

    // LOD를 함께 계산하는 지형 묶음 키다(UE LODGroupKey — 0은 묶음 없음, 상속, TND16).
    ROCKS_PROPERTY(Edit, Category = "LOD", Advanced, DisplayName = "LOD Group Key",
                   Help = "Terrains with the same non-zero key compute their LODs together.")
    uint32 lodGroupKey = 0;

    // LOD 사이 섞기 범위다(UE LODBlendRange, 0.01–1 — 상속).
    ROCKS_PROPERTY(Edit, Category = "LOD Distribution", DisplayName = "Blend Range", Min = 0.01,
                   Max = 1, Help = "Blend range between LODs.")
    float lodBlendRange = 0.1f;

    // 품질 수준마다 다른 LOD 값을 쓰는지다(UE bUseScalableLODSettings — 상속). 켜면 위 세 값
    // (lod0ScreenSize·lod0DistributionSetting·lodDistributionSetting) 대신 아래 세 값을 품질 수준
    // (quality.terrain)으로 읽고 배율 콘솔 변수를 곱하지 않는다.
    ROCKS_PROPERTY(Edit, Category = "LOD Distribution", DisplayName = "Use Scalable LOD Settings",
                   Help = "Whether the LOD distribution is specified per quality level. The LOD "
                          "distribution scale console variables are ignored then.")
    bool useScalableLodSettings = false;

    ROCKS_PROPERTY(Edit, Category = "LOD Distribution", EnableIf = "useScalableLodSettings",
                   DisplayName = "Scalable LOD 0 Screen Size",
                   Help = "Per quality level version of the LOD 0 screen size.")
    TerrainPerQualityFloat scalableLod0ScreenSize;

    ROCKS_PROPERTY(Edit, Category = "LOD Distribution", EnableIf = "useScalableLodSettings",
                   DisplayName = "Scalable LOD 0",
                   Help = "Per quality level version of the LOD 0 distribution.")
    TerrainPerQualityFloat scalableLod0DistributionSetting;

    ROCKS_PROPERTY(Edit, Category = "LOD Distribution", EnableIf = "useScalableLodSettings",
                   DisplayName = "Scalable Other LODs",
                   Help = "Per quality level version of the distribution for the other LODs.")
    TerrainPerQualityFloat scalableLodDistributionSetting;

    // 칠 layer 이름 → 설정이다(UE TargetLayers — 상속, 칠 도구가 고치므로 세부 창에서는 보기만).
    ROCKS_PROPERTY(DisplayOnly, Category = "Target Layers",
                   Help = "Paint layers of this terrain, by name.")
    OrderedMap<Name, TerrainTargetLayerSettings> targetLayers;

    // 그림자를 드리우는지다(UE CastShadow — 덮어쓰기 가능). 아래 여섯은 이것이 참일 때만 뜻이 있다.
    ROCKS_PROPERTY(Edit, Category = "Lighting",
                   Help = "Whether the terrain components cast a shadow.")
    bool castShadow = true;

    ROCKS_PROPERTY(Edit, Category = "Lighting", Advanced, EnableIf = "castShadow",
                   DisplayName = "Dynamic Shadow",
                   Help = "Whether the terrain casts shadows from dynamic shadowing.")
    bool castDynamicShadow = true;

    // 구운 조명에 그림자를 드리우는지다(UE bCastStaticShadow — 덮어쓰기 가능).
    ROCKS_PROPERTY(Edit, Category = "Lighting", Advanced, EnableIf = "castShadow",
                   DisplayName = "Static Shadow",
                   Help = "Whether the terrain casts shadows into baked lighting.")
    bool castStaticShadow = true;

    ROCKS_PROPERTY(Edit, Category = "Lighting", Advanced, EnableIf = "castShadow",
                   DisplayName = "Contact Shadow",
                   Help = "Whether the terrain casts contact shadows.")
    bool castContactShadow = true;

    ROCKS_PROPERTY(Edit, Category = "Lighting", Advanced, EnableIf = "castShadow",
                   DisplayName = "Far Shadow",
                   Help = "Whether the terrain renders into the far shadow cascades.")
    bool castFarShadow = true;

    ROCKS_PROPERTY(Edit, Category = "Lighting", Advanced, EnableIf = "castShadow",
                   DisplayName = "Hidden Shadow",
                   Help = "Whether the terrain casts shadows even when hidden.")
    bool castHiddenShadow = false;

    ROCKS_PROPERTY(Edit, Category = "Lighting", Advanced, EnableIf = "castShadow",
                   DisplayName = "Shadow Two Sided",
                   Help = "Whether the terrain casts shadows as if its material were two sided.")
    bool castShadowAsTwoSided = false;

    // 무엇이 달라졌을 때 가상 그림자를 다시 그리는가다(UE ShadowCacheInvalidationBehavior —
    // 덮어쓰기 가능). 지형에서 Static은 Rigid와 같다.
    ROCKS_PROPERTY(Edit, Category = "Lighting", Advanced, EnableIf = "castShadow",
                   Help = "What makes virtual shadows redraw the terrain. Rigid ignores world "
                          "position offset.")
    ShadowCacheBehavior shadowCacheBehavior = ShadowCacheBehavior::Auto;

    // distance field 조명·그림자에 기여하는지다(UE bAffectDistanceFieldLighting — 덮어쓰기 가능).
    ROCKS_PROPERTY(Edit, Category = "Lighting", Advanced,
                   Help = "Whether the terrain contributes to distance field lighting and shadows.")
    bool affectDistanceFieldLighting = true;

    // 동적 간접 조명에 기여하는지다(UE bAffectDynamicIndirectLighting — 덮어쓰기 가능).
    ROCKS_PROPERTY(Edit, Category = "Lighting", Advanced,
                   Help = "Whether the terrain contributes to dynamic indirect lighting.")
    bool affectDynamicIndirectLighting = true;

    // 조명 채널이다(UE LightingChannels — 덮어쓰기 가능).
    ROCKS_PROPERTY(Edit, Category = "Lighting", Advanced,
                   Help = "Lighting channels the terrain is affected by.")
    LightingChannels lightingChannels{};

    // custom depth pass에 그리는지와 그 stencil 값이다(UE bRenderCustomDepth·
    // CustomDepthStencilWriteMask·CustomDepthStencilValue — 덮어쓰기 가능, 값은 0–255).
    ROCKS_PROPERTY(Edit, Category = "Rendering", Advanced, DisplayName = "Render CustomDepth Pass",
                   Help = "Whether the terrain is rendered in the custom depth pass.")
    bool renderCustomDepth = false;

    ROCKS_PROPERTY(Edit, Category = "Rendering", Advanced,
                   Help = "Mask used for stencil buffer writes in the custom depth pass.")
    RendererStencilMask customDepthStencilWriteMask = RendererStencilMask::Default;

    ROCKS_PROPERTY(Edit, Category = "Rendering", Advanced,
                   DisplayName = "CustomDepth Stencil Value", Min = 0, Max = 255,
                   Help = "Stencil value written in the custom depth pass.")
    int32 customDepthStencilValue = 0;

    // 장면에서 뚫린 자리(holdout)로 그리는지다(UE bHoldout — 덮어쓰기 가능).
    ROCKS_PROPERTY(Edit, Category = "Rendering", Advanced,
                   Help = "Whether the terrain is rendered as a holdout.")
    bool holdout = false;

    // 설계 최대 그리기 거리(cm, 0 = 제한 없음)다(UE LDMaxDrawDistance — 덮어쓰기 가능).
    ROCKS_PROPERTY(Edit, Category = "Rendering", Advanced,
                   DisplayName = "Desired Max Draw Distance", Min = 0, Units = "Centimeters",
                   Help = "Maximum draw distance of the terrain components (0 means no limit).")
    float maxDrawDistance = 0.0f;

    // 텍스처 스트리밍이 화면에 필요한 크기에 곱하는 값이다(UE StreamingDistanceMultiplier —
    // 덮어쓰기 가능). 크면 더 멀리서도 선명한 텍스처를 올린다. 0이면 가장 작은 mip만 요구한다.
    // 음수는 0으로 본다. 가상 텍스처의 페이지에 그릴 때 필요한 크기에는 곱하지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Texture Streaming", Advanced, Min = 0,
                   Help = "Scales the distance at which the textures of the terrain material are "
                          "streamed in. Higher values keep sharper textures at a distance.")
    float streamingDistanceMultiplier = 1.0f;

    // bounds의 Z 넓힘(cm)이다(UE Negative·PositiveZBoundsExtension — 덮어쓰기 가능, world position
    // offset으로 모양을 바꾸는 머티리얼용).
    ROCKS_PROPERTY(Edit, Category = "Terrain", Units = "Centimeters",
                   Help = "Extends the terrain bounds downward.")
    float negativeZBoundsExtension = 0.0f;

    ROCKS_PROPERTY(Edit, Category = "Terrain", Units = "Centimeters",
                   Help = "Extends the terrain bounds upward.")
    float positiveZBoundsExtension = 0.0f;

    // 지형 머티리얼이다(UE LandscapeMaterial — 덮어쓰기 가능). 비면 엔진 기본 머티리얼이다.
    // region이 덮어쓰고 비워 두어도 주인 값으로 넘어가지 않는다(UE와 같다).
    ROCKS_PROPERTY(Edit, Category = "Terrain", DisplayName = "Terrain Material",
                   Help = "Material used to render the terrain.")
    SoftObjectRef<MaterialBase> terrainMaterial;

    // 구멍을 칠한 component의 머티리얼이다(UE LandscapeHoleMaterial — 덮어쓰기 가능). 비면
    // terrainMaterial을 쓰고, 그것이 Opaque면 Masked로 바꿔 쓴다(14.7.1절). region이 비워 두어도
    // 주인 값으로 넘어가지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Terrain", Advanced, DisplayName = "Terrain Hole Material",
                   Help = "Material used to render terrain components with holes. If not set, the "
                          "terrain material is used and an opaque one is rendered as masked.")
    SoftObjectRef<MaterialBase> terrainHoleMaterial;

    // LOD마다 바꿔 쓰는 머티리얼이다(UE PerLODOverrideMaterials — 덮어쓰기 가능). LOD 0 항목은
    // 자기 항목이 없는 뒤 LOD에도 쓰인다(3.10.1절).
    ROCKS_PROPERTY(Edit, Category = "Terrain", Advanced, DisplayName = "Per LOD Override Materials",
                   Help = "Materials that replace the terrain material at specific LOD levels.")
    Array<TerrainPerLodMaterial> perLodOverrideMaterials;

    // 실행 중에 머티리얼 값을 바꿀 수 있게 한다(UE bUseDynamicMaterialInstance — 덮어쓰기 가능).
    // 끄면 SetTerrainMaterial…ParameterValue가 값을 받지 않는다. 그리는 방식은 같다(14장 TND-M3).
    ROCKS_PROPERTY(Edit, Category = "Terrain", Advanced,
                   Help = "Whether the terrain material parameters can be changed at run time.")
    bool useDynamicMaterialInstance = false;

    // 칠 layer에 물리 재질이 없을 때 칸 재질이다(UE DefaultPhysMaterial — 덮어쓰기 가능, 비면 엔진
    // 기본 재질). 바뀌면 충돌 데이터를 다시 만든다(4.6절 5).
    ROCKS_PROPERTY(Edit, Category = "Terrain",
                   Help = "Default physical material, used when no per-layer physical material is "
                          "set.")
    SoftObjectRef<PhysicalMaterial> defaultPhysicalMaterial;

    // 복잡 충돌을 만들 heightmap mip이다(UE CollisionMipLevel — 덮어쓰기 가능, 0 = 전체 해상도). 쓸
    // 때 [0, CeilLogTwo(subsectionSizeQuads + 1) − 1]로 clamp한다(4.6절 4).
    ROCKS_PROPERTY(Edit, Category = "Collision", Min = 0,
                   Help = "Heightmap mip level used to generate the complex collision (0 is the "
                          "full resolution).")
    int32 collisionMipLevel = 0;

    // 단순 충돌을 만들 heightmap mip이다(UE SimpleCollisionMipLevel — 덮어쓰기 가능). 복잡 mip보다
    // 클 때만 단순 형상을 따로 둔다.
    ROCKS_PROPERTY(Edit, Category = "Collision", Min = 0,
                   Help = "Heightmap mip level used to generate the simple collision. It is used "
                          "only when greater than the collision mip level.")
    int32 simpleCollisionMipLevel = 0;

    // 충돌 component의 profile·충돌 켬·object type·응답이다(UE BodyInstance — 덮어쓰기 가능, 빈
    // profile은 BlockAll).
    ROCKS_PROPERTY(Edit, Category = "Collision", DisplayName = "Collision",
                   Help = "Collision settings of the terrain collision components.")
    BodyCollisionDefaults bodyCollision;

    // 충돌 component가 overlap 사건을 낼지다(UE bGenerateOverlapEvents — 덮어쓰기 가능).
    ROCKS_PROPERTY(Edit, Category = "Collision",
                   Help = "Whether the terrain collision components generate overlap events.")
    bool generateOverlapEvents = false;

    // 지형을 navmesh에 넣을지다(UE bUsedForNavigation — 덮어쓰기 가능). 아무도 걷지 않는 먼 배경
    // 지형이면 끈다.
    ROCKS_PROPERTY(Edit, Category = "Navigation",
                   Help = "Whether the terrain is ever navigated on. Turn it off for faraway "
                          "background terrains.")
    bool usedForNavigation = true;

    // 지형 표면 아래에 navmesh가 생기지 않게 채운다(UE bFillCollisionUnderLandscapeForNavmesh —
    // 덮어쓰기 가능, Docs/Design/Navigation 11.3절). 동굴 자리는 NavModifierVolume의
    // maskFillCollisionUnderneath로 뺀다.
    ROCKS_PROPERTY(Edit, Category = "Navigation",
                   Help = "Prevent the navigation mesh from being generated under the terrain "
                          "surface.")
    bool fillCollisionUnderTerrainForNavmesh = false;

    // 그래픽 backend가 없는 profile(전용 서버)로 쿠킹할 때 충돌 데이터를 뺀다(UE
    // bStripPhysicsWhenCookedServer — 덮어쓰기 가능). 그 서버에서는 지형에 닿는 것이 없고 높이
    // 질의가 답하지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Terrain", Advanced,
                   Help = "Strip the terrain collision when the level is cooked for a dedicated "
                          "server.")
    bool stripPhysicsWhenCookedServer = false;

    // 머티리얼의 grass 이름을 다른 grass 종류로 바꾼다(UE GrassTypesOverrides — 덮어쓰기 가능,
    // 6.8.1절). 목록에 없는 이름은 머티리얼 노드의 종류를 쓴다.
    ROCKS_PROPERTY(Edit, Category = "Grass",
                   Help = "Replaces the grass types of the terrain material by grass name.")
    Array<TerrainGrassTypeOverride> grassTypeOverrides;

    // Polyte를 그릴 수 있는 곳에서 지형을 Polyte 메시로 그린다(UE bEnableNanite — 상속,
    // Docs/Design/Terrain 16장). 메시는 레벨을 저장할 때 만든다. 그 밖에서는 heightmap으로 그린다.
    ROCKS_PROPERTY(Edit, Category = "Polyte", DisplayName = "Enable Polyte",
                   Help = "Render the terrain as Polyte meshes where Polyte is supported. The "
                          "meshes are built when the level is saved. World Position Offset of the "
                          "terrain material does not move them.")
    bool enablePolyte = false;

    // 지형을 그려 넣을 RuntimeVirtualTexture 에셋이다(UE RuntimeVirtualTextures — 덮어쓰기 가능,
    // Docs/Design/VirtualTexture 8.1절). 머티리얼에 RuntimeVirtualTextureOutput이 있어야 하고, 같은
    // 에셋을 쓰는 VirtualTextureVolumeComponent가 지형을 덮어야 한다. 8개까지다.
    ROCKS_PROPERTY(Edit, Category = "Virtual Texture", MaxElements = 8,
                   DisplayName = "Draw In Virtual Textures",
                   Help = "Runtime virtual textures the terrain draws into. The terrain material "
                          "needs a runtime virtual texture output, and a volume that uses the "
                          "same asset has to cover the terrain.")
    Array<SoftObjectRef<Object>> virtualTextures;

    // 페이지마다 메시 대신 가장 거친 격자를 그리고 높이는 픽셀에서 읽는지와, 그때 화면의 LOD 0
    // 메시와 같은 삼각형으로 보간하는지다(UE bVirtualTextureRenderWithQuad·
    // bVirtualTextureRenderWithQuadHQ — 덮어쓰기 가능). 지형과 볼륨의 위쪽이 나란하지 않으면 메시로
    // 그린다.
    ROCKS_PROPERTY(Edit, Category = "Virtual Texture", Advanced, DisplayName = "Render With Quad",
                   Help = "Draw the terrain into virtual texture pages with the coarsest grid and "
                          "read the height per pixel. The volume has to be parallel to the "
                          "terrain, otherwise the terrain mesh is drawn.")
    bool virtualTextureRenderWithQuad = false;

    ROCKS_PROPERTY(Edit, Category = "Virtual Texture", Advanced,
                   DisplayName = "High Quality Per Pixel Height",
                   EnableIf = "virtualTextureRenderWithQuad",
                   Help = "Interpolate the height read per pixel over the same triangles as the "
                          "most detailed terrain mesh.")
    bool virtualTextureQuadHighQuality = true;

    // 페이지에 쓸 LOD의 수에서 하나를 뺀 값과 고른 LOD에 더하는 값이다(UE VirtualTextureNumLods·
    // VirtualTextureLodBias, 0–7 — 덮어쓰기 가능).
    ROCKS_PROPERTY(Edit, Category = "Virtual Texture", Advanced,
                   DisplayName = "Virtual Texture Num LODs", Min = 0, Max = 7,
                   EnableIf = "!virtualTextureRenderWithQuad",
                   Help = "Number of mesh LODs used when drawing into virtual textures. Lower "
                          "values draw fewer vertices but follow the terrain less exactly.")
    int32 virtualTextureNumLods = 6;

    ROCKS_PROPERTY(Edit, Category = "Virtual Texture", Advanced,
                   DisplayName = "Virtual Texture LOD Bias", Min = 0, Max = 7,
                   EnableIf = "!virtualTextureRenderWithQuad",
                   Help = "Added to the mesh LOD when drawing into virtual textures. Higher values "
                          "use coarser LODs.")
    int32 virtualTextureLodBias = 0;

    // 가상 텍스처에 그리는 지형을 주 pass에도 그리는지다(UE VirtualTextureRenderPassType — 덮어쓰기
    // 가능). 목록이 비면 뜻이 없다.
    ROCKS_PROPERTY(Edit, Category = "Virtual Texture", DisplayName = "Draw In Main Pass",
                   Help = "Whether a terrain that draws into virtual textures is also drawn in the "
                          "main pass.")
    VirtualTextureMainPass virtualTextureMainPass = VirtualTextureMainPass::Always;

    // Polyte 메시의 묶음이다(공유 속성 아님 — proxy마다). 저장 전 처리가 채우고, 게임은 이것으로
    // 메시를 찾는다. 직접 고치지 않는다.
    ROCKS_PROPERTY()
    Array<TerrainPolyteGroup> polyteGroups;

#if ROCKS_WITH_EDITOR_DATA
    // component 하나에 칠할 수 있는 칠 layer 수 상한이다(UE MaxPaintedLayersPerComponent — 0은 상한
    // 없음, 덮어쓰기 가능, 에디터 전용).
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Terrain", Min = 0,
                   Help = "Maximum number of paint layers painted on one component (0 means no "
                          "limit).")
    int32 maxPaintedLayersPerComponent = 0;

    // 지형 머티리얼의 World Position Offset이 표면을 옮긴 높이를 충돌에도 넣는다(4.7절 — UE
    // bBakeMaterialPositionOffsetIntoCollision, 상속, 에디터 전용: 게임은 구운 충돌을 읽는다).
    // 세로로 옮긴 것만이다. grass map과 함께 다시 만든다.
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Collision", Advanced,
                   Help =
                       "Bake the vertical world position offset of the terrain material into the "
                       "collision heightfield. Only vertical (Z) offsets are supported.")
    bool bakeMaterialPositionOffsetIntoCollision = false;

    // Polyte 메시의 모양이다(UE NaniteLODIndex, bNaniteSkirtEnabled, NaniteSkirtDepth,
    // NanitePositionPrecision, NaniteMaxEdgeLengthFactor — 상속, 에디터 전용: 게임은 만든 메시를
    // 읽는다). TerrainPolyteSettings::Decide가 범위를 맞춘다.
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Polyte", Advanced,
                   DisplayName = "Polyte LOD Index", EnableIf = "enablePolyte", Min = 0,
                   Help = "Terrain LOD level the Polyte meshes are built from. 0 is the full "
                          "resolution.")
    int32 polyteLodIndex = 0;

    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Polyte", Advanced, DisplayName = "Polyte Skirt",
                   EnableIf = "enablePolyte",
                   Help = "Add a skirt that hangs down from the borders of the Polyte meshes.")
    bool polyteSkirtEnabled = false;

    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Polyte", Advanced,
                   DisplayName = "Polyte Skirt Depth",
                   EnableIf = "enablePolyte && polyteSkirtEnabled", Min = 0,
                   Help = "Depth of the skirt, in the local units of the terrain (before its "
                          "scale).")
    float polyteSkirtDepth = 0.1f;

    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Polyte", Advanced,
                   DisplayName = "Polyte Position Precision", EnableIf = "enablePolyte",
                   Help =
                       "Added to the position precision chosen from the terrain scale. Each step "
                       "halves the position grid spacing of the Polyte meshes.")
    int32 polytePositionPrecision = 0;

    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Polyte", Advanced,
                   DisplayName = "Polyte Max Edge Length Factor", EnableIf = "enablePolyte",
                   Min = 0,
                   Help = "Limits how long the edges of the simplified Polyte triangles become.")
    float polyteMaxEdgeLengthFactor = TerrainPolyteSettings::DefaultMaxEdgeLengthFactor;
#endif

    // 선언 root(UE RootComponent)의 handle이다. SpawnActor부터 있고 파괴되면 null이다.
    ObjectHandle SceneRootHandle() const noexcept {
        return sceneRoot.Handle();
    }

    // 이 proxy의 LOD 설정 입력이다(Docs/Design/Terrain 3.10.1절). quality는 품질 수준이고
    // useScalableLodSettings일 때만 쓴다. forcedLod는 component 값이라 부르는 쪽이 채운다.
    TerrainLodInput LodInput(int32 quality) const noexcept;

    // component에 넣을 렌더 값이다(위 그림자·조명·조명 채널·custom depth·holdout·최대 그리기 거리).
    TerrainSharedRenderSettings SharedRenderSettings() const noexcept;

    // 소유 component 중 파괴 대기가 아닌 TerrainComponent를 소유 순서로 out에 담는다(먼저 비운다 —
    // 등록을 거부당한 component는 파괴 대기라 빠진다). 이 Actor의 Borrow 범위(World::With 안)에서
    // 부른다. 오류: World에 붙지 않음 InvalidArgument, component를 빌리지 못함(형이 다른 것은
    // 오류가 아니라 건너뛴다)은 그 오류, 할당 실패 OutOfMemory(오류면 out은 빈다). 예:
    // Array<ObjectHandle> components(allocator); (void)proxy.TerrainComponents(components);
    Result<void> TerrainComponents(Array<ObjectHandle>& out) const noexcept;

    // 충돌 형상의 world 높이(cm)다(Docs/Design/Terrain 4.6절 6 — UE
    // ALandscapeProxy::GetHeightAtLocation). 같은 지형의 어느 proxy에서 불러도 같은 값이다(지형
    // 색인의 충돌 칸 테이블에서 찾는다 — TerrainWorldSubsystem::CollisionHeightAtLocation). World에
    // 붙지 않았거나 지형·충돌 component·데이터·고른 형상이 없으면 비움이다. 구멍 칸도 값을 준다.
    // 이 Actor를 빌린 채(World::With 안) 불러도 된다.
    //
    // 사용 예:
    //   if (auto z = proxy.GetHeightAtLocation(Vec3d(1200.0, 350.0, 0.0))) {
    //       spawn.z = *z + clearance;
    //   }
    Optional<double> GetHeightAtLocation(
        const Vec3d& location,
        TerrainHeightfieldSource source = TerrainHeightfieldSource::Complex) const noexcept;

    // 충돌 형상 칸의 물리 재질 에셋 id다(UE ALandscapeProxy::GetPhysicalMaterialAtLocation). 빈
    // id는 엔진 기본 재질이다. 구멍 칸·재질 테이블 밖 번호는 비움이고, 나머지 비움 조건은
    // GetHeightAtLocation과 같다.
    //
    // 사용 예:
    //   if (auto material = proxy.GetPhysicalMaterialAtLocation(foot)) {
    //       PlayFootstep(*material);
    //   }
    Optional<AssetId> GetPhysicalMaterialAtLocation(
        const Vec3d& location,
        TerrainHeightfieldSource source = TerrainHeightfieldSource::Complex) const noexcept;

    // 렌더 값을 모든 TerrainComponent에 넣는다(UE PostEditChangeProperty의 component 갱신). 이
    // Actor의 Borrow 범위에서 부른다. 오류: TerrainComponents의 오류, 첫 넣기 실패
    // (TerrainSharedRenderSettings::ApplyTo — 나머지 component에도 넣어 본다).
    Result<void> PushSharedRenderSettings() noexcept;

    // 소유 component들의 heightmap 자리와 weightmap 묶음을 한 번에 바꾼다(Docs/Design/Terrain
    // 3.10.2절·14.7.2절 — 지형 도구와 쿠킹 적재가 부른다). 모두 검사한 뒤 바꾸므로 오류면 아무것도
    // 바뀌지 않고 slots도 그대로다. 성공하면 slots의 값은 옮겨져 빈다. 넘기지 않은 component는
    // 그대로다. 이 Actor의 Borrow 범위에서 부른다. 오류: World에 붙지 않음·이 proxy의
    // TerrainComponent가 아님 InvalidArgument, TerrainComponent::ValidateHeightmapSlot과
    // ValidateWeightmaps의 오류, component를 빌리지 못한 오류.
    //
    // 사용 예:
    //   Array<TerrainRenderDataAssignment> slots(allocator);   // component마다 하나
    //   if (auto set = proxy.SetRenderData(slots.View()); !set) { return set; }
    Result<void> SetRenderData(Span<TerrainRenderDataAssignment> slots) noexcept;

    // weightmap 묶음만 바꾼다(칠한 layer가 늘거나 준 뒤). heightmap 자리는 그대로다. 나머지 규칙은
    // SetRenderData와 같다.
    Result<void> SetWeightmaps(Span<TerrainWeightmapsAssignment> assignments) noexcept;

    // 이 proxy의 모든 component가 그리는 머티리얼의 파라미터 값을 바꾼다(Docs/Design/Terrain
    // 14.7.4절 — UE SetLandscapeMaterialScalarParameterValue 등). 다른 proxy(region)에는 따로
    // 부른다. 그 이름이 없거나 종류가 다른 머티리얼은 건너뛴다. 값은 proxy가 갖고 있어 나중에
    // 등록한 component와 새 조합에도 들어간다. 저장하지 않고 undo와 Tryout 복제에도 없다. 같은
    // 이름을 다시 주면 종류가 달라도 새 값으로 바뀐다. 셰이더를 컴파일하지 않고 component를 다시
    // 보내지 않는다. 이 Actor의 Borrow 범위에서 부른다.
    //
    // 오류(값 그대로): useDynamicMaterialInstance가 꺼짐 Unsupported, 빈 이름이나 World에 붙지 않음
    // InvalidArgument, TerrainComponents의 오류, 할당 실패. 값을 받아 둔 뒤 어느 component에 넣지
    // 못하면 그 component를 다시 보낸다(그것도 실패하면 Error 로그).
    //
    // 사용 예:
    //   proxy.useDynamicMaterialInstance = true;   // 보통 에디터에서 켠다
    //   (void)proxy.SetTerrainMaterialScalarParameterValue(wetness, 0.6f);
    //   (void)proxy.ClearTerrainMaterialParameterValues();   // 머티리얼 에셋의 값으로
    Result<void> SetTerrainMaterialScalarParameterValue(Name parameter, float value) noexcept;
    Result<void> SetTerrainMaterialVectorParameterValue(Name parameter,
                                                        const LinearColor& value) noexcept;
    // texture가 null이면 텍스처 없음이다(RenderMaterialScene::SetTexture).
    Result<void> SetTerrainMaterialTextureParameterValue(Name parameter, AssetId texture) noexcept;

    // 위 함수로 준 값을 모두 지운다. 준 값이 없으면 아무것도 하지 않는다. 오류(값 그대로):
    // TerrainComponents의 오류.
    Result<void> ClearTerrainMaterialParameterValues() noexcept;

    // component의 머티리얼에 넣을 값과 그 번호다. 값이 바뀔 때마다 번호가 오른다.
    // useDynamicMaterialInstance가 꺼졌으면 값이 없고 번호가 0이다. 다음 값 바꾸기까지 유효하다.
    Span<const TerrainMaterialParameterValue> MaterialParameterValues() const noexcept {
        return useDynamicMaterialInstance ? materialParameters_.View()
                                          : Span<const TerrainMaterialParameterValue>();
    }

    uint64 MaterialParameterRevision() const noexcept {
        return useDynamicMaterialInstance ? materialParameterRevision_ : 0;
    }

    // 모든 TerrainComponent의 렌더 값을 다시 보낸다(TerrainComponent::ResendRenderValues). LOD·
    // 머티리얼·bounds 필드를 코드로 직접 바꾼 뒤 부른다(편집·undo·region 맞춤은 스스로 부른다).
    // 이 Actor의 Borrow 범위에서 부른다. 오류: TerrainComponents의 오류.
    Result<void> ResendRenderValues() noexcept;

#if ROCKS_WITH_EDITOR_DATA
    // 사본을 다른 지형으로 만든다(Docs/Design/Terrain 19.5절): terrainGuid와 component의 편집
    // 데이터가 가리키는 edit layer의 GUID를 새로 짓고, 이웃 지형의 경계와 Polyte 묶음을 비운다.
    Result<void> OnDuplicated(ActorDuplicateContext& context) noexcept override;

    // Tryout World 복제가 렌더 자료(공유 텍스처와 component마다의 자리)를 싣는 hook 짝이다
    // (Docs/Design/Terrain 3.10.3절 "Tryout", <Object/NativeEditData.h>). 직접 부르지 않는다 —
    // AppendNativeEditData·ApplyNativeEditData가 부른다.
    //
    // 쓰기: 용도가 Tryout일 때만 쓰고 다른 용도에서는 아무것도 붙이지 않는다(편집 World는 병합
    // 결과에서 다시 만든다). 오류: component를 빌리지 못한 오류, 할당 실패.
    Result<void> WriteNativeEditData(NativeEditDataWriter& out) const noexcept;

    // 읽기: 자료를 들고 있다가 component가 등록될 때 TakePendingRenderData로 준다. Actor의
    // component 등록이 끝나면 남은 자료를 버린다(나중에 더한 component가 옛 자료를 받지 않게). 0
    // byte면 들고 있던 것만 비운다. 오류(들고 있는 자료가 없다): 손상 CorruptData, 할당
    // OutOfMemory.
    Result<void> ReadNativeEditData(NativeEditDataReader& in) noexcept;
#endif

    // sectionBase component에 주려고 들고 있는 렌더 자료를 out으로 옮긴다. 있었으면 참이다(한 번만
    // 준다). TerrainComponent가 등록될 때 부른다.
    bool TakePendingRenderData(IntVec2 componentBase, TerrainPendingRenderData& out) noexcept;

    // 충돌 component에 넣을 값이다(bodyCollision 깊은 사본·generateOverlapEvents·내비 값 둘 —
    // 4.5·4.6절). 오류: 할당 실패 OutOfMemory.
    Result<TerrainSharedCollisionSettings> SharedCollisionSettings() const noexcept;

    // 소유 component 중 파괴 대기가 아닌 TerrainCollisionComponent를 소유 순서로 out에 담는다
    // (TerrainComponents와 같은 규칙·오류).
    Result<void> TerrainCollisionComponents(Array<ObjectHandle>& out) const noexcept;

    // 충돌 값을 모든 TerrainCollisionComponent에 넣는다(렌더 값과 같은 때). 이 Actor의 Borrow
    // 범위에서 부른다. 오류: SharedCollisionSettings·TerrainCollisionComponents의 오류, 첫 넣기
    // 실패(나머지 component에도 넣어 본다).
    Result<void> PushSharedCollisionSettings() noexcept;

    // 선언 subobject 기본이다(root Mobility Static — UE ALandscapeProxy 생성자).
    static Result<void> InitSubobjectDefaults(SubobjectDefaultsContext& context) noexcept;

    // 주인 Terrain이면 그 객체, 아니면 nullptr이다(UE Cast<ALandscape>).
    virtual Terrain* AsTerrain() noexcept {
        return nullptr;
    }

    // region(TerrainRegion)이면 그 객체, 아니면 nullptr이다(UE Cast<ALandscapeStreamingProxy>).
    virtual TerrainRegion* AsRegion() noexcept {
        return nullptr;
    }

protected:
    ROCKS_PROPERTY(Subobject, Root) ObjectRef<SceneComponent> sceneRoot;

    // World의 지형 색인(TerrainWorldSubsystem)에 들고 난다(EngineRuntime 17.8절 Component 등록 hook
    // 짝 — UE PostRegisterAllComponents·UnregisterAllComponents, 편집 World도). subsystem이 없는
    // World에서는 아무것도 하지 않는다.
    void OnFrameworkComponentsRegistered() noexcept final;
    void OnFrameworkComponentsUnregistering() noexcept final;

private:
    // 값 하나를 받아 두고 component들에 넣는다.
    Result<void> SetMaterialParameter(const TerrainMaterialParameterValue& value) noexcept;

#if ROCKS_WITH_EDITOR_DATA
    // 편집(취소 포함)·undo 뒤 렌더 값을 component에 다시 넣는다(component 값은 Transaction이
    // 기록하지 않는다). 충돌 값이 바뀌었으면 Collision을 예약한다(진행 중 미리보기 제외).
    void AfterEdit(const EditChange& change) noexcept;
    void AfterUndo(const UndoEvent& event) noexcept;

    // 충돌 값(mip 둘·기본 물리 재질)을 기억 값으로 맞춘다(등록 때 — 예약하지 않는다).
    void RememberCollisionValues() noexcept;

    // 충돌 값이 기억 값과 다르면 이 proxy의 TerrainComponent 가운데 지형 색인 칸 테이블에 든 것마다
    // Collision을 예약하고 기억 값을 맞춘다(Docs/Design/Terrain 4.6절 5 TN3c2 세부 — UE
    // RecreateCollisionComponents·ChangedPhysMaterial). 예약이 하나라도 실패하면 나머지는 예약하고
    // Error 로그를 남긴 뒤 실패 마커를 켠다(다음 편집·undo는 값과 상관없이 다시 예약한다). 지형
    // 색인이 없는 World면 아무것도 하지 않고, 색인에 이 지형이 없으면 기억 값만 맞춘다(병합을
    // 처리할 곳이 없다).
    void ReserveCollisionIfChanged() noexcept;
#endif

    // 마지막으로 Collision을 예약한(또는 등록 때 맞춘) 충돌 값과 예약 실패 마커다(리플렉션 밖 —
    // 저장·기록하지 않는다). 에디터 데이터 빌드만 쓰지만, 리플렉션 헤더의 native 선언은 조건
    // 블록 안에 둘 수 없어(RMC2501) 늘 둔다.
    ROCKS_NATIVE() int32 reservedCollisionMipLevel_ = 0;
    ROCKS_NATIVE() int32 reservedSimpleCollisionMipLevel_ = 0;
    ROCKS_NATIVE() AssetId reservedPhysicalMaterial_ {};
    ROCKS_NATIVE() bool collisionReserveFailed_ = false;

    // 아직 등록되지 않은 component에 줄 heightmap 자리다(Tryout 복제 — ReadNativeEditData).
    ROCKS_NATIVE() Array<TerrainPendingRenderData> pendingRenderData_;

    // 실행 중에 준 머티리얼 값과 그 번호다(14.7.4절 — 저장하지 않는다).
    ROCKS_NATIVE() Array<TerrainMaterialParameterValue> materialParameters_;
    ROCKS_NATIVE() uint64 materialParameterRevision_ = 0;
};

} // namespace rocks
