#pragma once

#include "../Material/BakeSupplyView.h"
#include "../Texture/BakeTextureSource.h"
#include "BakeDiagnosticDetail.h"
#include "Cache/MaterialBuild.h"
#include "Cache/MaterialTextureCheck.h"
#include "Cache/MaterialTranslationRecord.h"
#include "Cache/MeshBuild.h"

#include <AssetRuntime/AssetDiagnostic.h>
#include <Base/NumericLimits.h>
#include <Core/CancelToken.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Guid.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/VolumeShape.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Ignis/BakeDiagnostic.h>
#include <Ignis/BakeExtractOptions.h>
#include <Ignis/BakeExtractResult.h>
#include <Ignis/BakeSurfaceStats.h>
#include <Ignis/BakeTargetLevel.h>
#include <IgnisCore/Scene/BakeScene.h>
#include <LevelAssetsEditor/SavedInstanceGroup.h>
#include <MaterialSchema/MaterialParameterMetadata.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <RenderData/RenderLightDesc.h>
#include <World/Lights/LightProfileBrightness.h>
#include <World/Primitives/LightmapType.h>

// 굽기 장면 추출의 내부 상태다(Docs/Design/Ignis 14.8.4절). World 순회가 snapshot을 모으고, 메시
// 단계가 메시를 빌드·검사하고, 조립 단계가 원점·정렬·번호를 정해 BakeScene을 채운다.
namespace rocks {

class BakeExtractCache;
class EditorPackageSet;
class NuggetCache;
class SavedInstanceSource;
class SavedInstanceSourceRegistry;
class World;
class WorkerScheduler;

namespace shader {

struct ShaderFormatFacts;

} // namespace shader

} // namespace rocks

namespace rocks::bake_extract {

class ExtractGameLane;

// 객체를 아직 EntityRef로 만들지 않은 진단이다(조립 단계가 정렬하고 바꾼다).
struct PendingDiagnostic {
    IgnisDiagnosticCode code = IgnisDiagnosticCode::NothingToBake;
    IgnisDiagnosticSeverity severity = IgnisDiagnosticSeverity::Info;
    ObjectHandle object{};
    LightBakeKey objectKey;
    bool hasObject = false;
    uint64 detail = 0;
    // 머티리얼 진단의 에셋·그래프 노드다(14.9.8절 — 다른 진단은 빈 값).
    AssetId asset;
    Guid node;
};

// 컴포넌트가 쓰는 메시 하나다(메시 에셋마다 한 번 빌드·검사한다). 스플라인으로 휜 모양은 곧은
// 메시에서 만든 원소를 따로 둔다(ExtractBentMeshes.h).
struct MeshAsset : MeshBuild {
    // straightMesh 값이다: 휜 모양이 아니다.
    static constexpr uint32 NotBent = NumericLimits<uint32>::Max();

    explicit MeshAsset(Allocator& allocator) noexcept
        : MeshBuild(allocator), checkNeeded(allocator) {
    }

    MeshAsset(MeshAsset&&) noexcept = default;
    MeshAsset& operator=(MeshAsset&&) noexcept = default;

    AssetId asset;
    // 하늘 전용 컴포넌트만 쓴다(14.12.5절).
    bool skyOnly = false;
    // 휜 모양이면 곧은 메시의 ExtractState::meshes 번호와, 실제 메시 상자로 만든 곡선의 해시다.
    // 둘이 휜 정점을 정한다.
    uint32 straightMesh = NotBent;
    ContentHash curveHash{};
    // LOD마다 라이트맵 UV 검사가 필요한지다(라이트맵을 받을 수 있는 인스턴스가 있음).
    Array<uint8> checkNeeded;
    // 이 메시를 쓰는 컴포넌트 가운데 굽기 키가 가장 작은 것이다(메시 단위 진단의 object).
    ObjectHandle firstUser{};
    LightBakeKey firstUserKey;
    bool hasUser = false;
    // ISM이 아닌 사용자 가운데 키가 가장 작은 것이다(메시 단위 라이트맵 진단 IGN002 detail
    // 3·IGN003·IGN009·IGN031의 object — ISM은 할당이 없어 후보가 아니다, IG3e1).
    ObjectHandle firstLightmapUser{};
    LightBakeKey firstLightmapUserKey;
    bool hasLightmapUser = false;
};

// 메시를 가진 컴포넌트가 있는 곳이다.
struct MeshPlacement {
    ObjectHandle component{};
    // Actor의 world 위치다(머티리얼 ActorPosition 값).
    Vec3d actorPosition;
    // 굽기 집합 Level의 컴포넌트인지다.
    bool inBuildSet = true;
    BakeTargetLevel level;
    // 컴포넌트가 든 Actor나 배치다.
    BakeInstanceOwner owner;
};

// 정적 메시 컴포넌트나, 컴포넌트가 저장한 인스턴스 묶음 하나의 snapshot이다(게임 스레드에서 값만
// 모은다).
struct MeshComponent : MeshPlacement {
    explicit MeshComponent(Allocator& allocator) noexcept
        : overrides(allocator), instanceWorlds(allocator), instanceIds(allocator) {
    }

    MeshComponent(MeshComponent&&) noexcept = default;
    MeshComponent& operator=(MeshComponent&&) noexcept = default;

    LightBakeKey key;
    // ExtractState::meshes 번호다. 휘는 메시는 메시 단계가 휜 모양의 번호로 바꾼다.
    uint32 mesh = 0;
    // 스플라인 곡선 값의 해시다(InstanceValues::bend). 휘지 않으면 0이다.
    ContentHash bend{};
    Mat4d world;
    // 컴포넌트 값에서 정해지는 플래그(그림자·양면·emissive·행렬식)다.
    uint32 flags = 0;
    float diffuseBoost = 1.0f;
    float emissiveBoost = 1.0f;
    LightmapType lightmapType = LightmapType::Default;
    bool overridesResolution = false;
    int32 overriddenResolution = 0;
    // 컴포넌트의 custom primitive data다(없는 번호, 비유한 값, −0은 0).
    float customPrimitiveData[material::MaxCustomPrimitiveDataFloats] = {};
    // 슬롯마다 컴포넌트 override 머티리얼이다(빈 값 = override 없음).
    Array<AssetId> overrides;
    // 굽지 않고 CapturedScene 하늘에만 보이는 컴포넌트다(Movable — 14.12.5절).
    bool skyOnly = false;
    // 하늘 capture에 보이는 설정이다. 실제로 찍는지는 거리도 본다(IsSkyCaptureTarget).
    bool visibleInSkyCapture = false;
    // ISM(IG3e1)이면 참이고 인스턴스마다 world 행렬(인스턴스 지역 × 컴포넌트 — 행 벡터)이다.
    bool instanced = false;
    Array<Mat4d> instanceWorlds;
    // 저장한 자료로 만드는 묶음이다(14.8.11절 — instanced도 참). 인스턴스마다 저장된 번호가 있고,
    // 메시와 재질이 같은 묶음끼리 표면을 나눠 쓴다.
    bool isSaved = false;
    Array<uint32> instanceIds;
    // 구운 가림의 항목을 하나 내는지다(14.8.12절). 조각의 변환이 여럿이면 첫 묶음만 낸다.
    bool givesEntry = false;
    // 인스턴스가 놓인 자리 전부의 해시다. 항목의 지문에 든다.
    ContentHash placedHash{};
};

// element번째 인스턴스의 저장되는 번호다(InstanceRecord::subIndex).
inline uint32 InstanceIdOf(const MeshComponent& component, uint32 element) noexcept {
    return component.isSaved ? component.instanceIds[element] : element;
}

// instanceWorlds의 element번째 world 행렬이다(ISM이 아니면 컴포넌트 행렬).
inline const Mat4d& InstanceWorld(const MeshComponent& component, uint32 element) noexcept {
    return component.instanced ? component.instanceWorlds[element] : component.world;
}

// 인스턴스 하나다(정렬 전 — 할당 판정이 끝난 값).
struct InstanceRecord {
    LightBakeKey key;
    // 저장되는 번호다(BakeInstance::subIndex). 정체와 순서, 난수에 쓴다.
    uint32 subIndex = 0;
    // MeshComponent::instanceWorlds의 자리다. 추출이 끝나면 없어지는 번호라 결과에 쓰지 않는다.
    uint32 element = 0;
    // ExtractState::meshComponents 번호와 LOD다.
    uint32 component = 0;
    uint32 lod = 0;
    uint32 flags = 0;
    // 라이트맵 해상도다(0 = 할당 없음).
    uint32 resolution = 0;
    // 굽기 집합에 들었을 때의 해상도다(BakeInstance::lightmapResolution).
    uint32 receivableResolution = 0;
};

// 광원 하나다(위치는 world double — 원점이 정해진 뒤 뺀다).
struct LightRecord {
    BakeLight light;
    Vec3d worldPosition;
    BakeTargetLevel level;
    // 광원 컴포넌트(텍스처 진단의 object)와, IES·rect source texture 에셋이다(빈 값 = 없음).
    ObjectHandle component{};
    AssetId ies;
    AssetId sourceTexture;
    Vec2 sourceTextureScale{1.0f, 1.0f};
    Vec2 sourceTextureOffset;
    // 레벨 지문에 쓰는 원래 값이다: 세기, 대기 투과율을 곱하기 전 색, IES 텍스처의 밝기다.
    float intensity = 0.0f;
    LinearColor color = LinearColor::White();
    LightProfileBrightness iesBrightness;
    // 대기 태양으로 골라 색에 대기 투과율을 곱했다(14.10.3절).
    bool isAtmosphereSun = false;
    // 항목 지문이다(14.9.10절).
    uint64 fingerprint = 0;
};

// 렌더 장면에 있는 directional 하나다. Movable도 넣는다: 대기 태양과 안개의 방향광은 렌더러가
// 고르는 대상과 같아야 구운 하늘과 실시간 하늘의 색이 맞는다.
struct DirectionalRecord {
    // 쓰지 않는 광원 번호다.
    static constexpr uint32 NotUsed = NumericLimits<uint32>::Max();

    ObjectHandle component{};
    LightBakeKey key;
    // 종류·방향·색·태양 번호·우선순위·실시간 그림자와 구름 칸(FillRenderCloudLight)만 채운다.
    render::RenderLightDesc desc;
    // 색에 지면까지의 대기 투과율을 곱한 조도다. 대기 광원이 아니거나 대기가 없으면 색 그대로다
    // (SelectSkyMedia가 채운다).
    Vec3d groundIlluminance;
    bool isMovable = false;

    // ExtractState::lights나 skyOnlyLights의 번호다(둘 가운데 하나만).
    uint32 light = NotUsed;
    uint32 skyOnlyLight = NotUsed;
};

// 하늘을 채우는 매질 컴포넌트들이다(보이는 것만). 종류마다 하나를 쓴다(SelectSkyMedia).
struct AtmosphereRecord {
    ObjectHandle component{};
    LightBakeKey key;
    render::RenderSkyAtmosphereDesc desc;
};

struct FogRecord {
    ObjectHandle component{};
    LightBakeKey key;
    render::RenderHeightFogDesc desc;
};

struct CloudRecord {
    ObjectHandle component{};
    LightBakeKey key;
    render::RenderVolumetricCloudDesc desc;
    // 빈 값이면 구름이 없는 것과 같다.
    AssetId material;
};

// 하늘에만 보일 수 있는 정적 메시 컴포넌트다. 하늘을 고른 뒤에 쓸지 정한다.
struct SkyMeshCandidate {
    AssetId mesh;
    MeshComponent component;
    // Static이면 Static sky light의 하늘에도 보인다.
    bool isStatic = false;
};

// 저장한 자료로 만드는 인스턴스 묶음이다. 순회가 적고, 하늘을 고른 뒤에 읽는다
// (ExtractSavedInstances.h).
struct SavedGroupRecord {
    explicit SavedGroupRecord(Allocator& allocator) noexcept
        : group(allocator), component(allocator) {
    }

    SavedGroupRecord(SavedGroupRecord&&) noexcept = default;
    SavedGroupRecord& operator=(SavedGroupRecord&&) noexcept = default;

    const SavedInstanceSource* source = nullptr;
    SavedInstanceGroup group;
    // 인스턴스 배열만 비어 있다.
    MeshComponent component;
};

// 굽기가 다루지 않는 종류라 하늘에 넣지 못하는 컴포넌트다(IGN036). 상자는 world 경계다.
struct SkySkippedPrimitive {
    ObjectHandle component{};
    LightBakeKey key;
    // Static이 아니면 Static sky light의 하늘에는 원래 없다(정적 메시와 같은 규칙).
    bool isStatic = false;
    Vec3d boxCenter;
    Vec3d boxExtent;
};

// 순회한 Level 하나다(편입 순서).
struct TargetLevelRecord {
    BakeTargetLevel target;
    bool main = false;
    bool inBuildSet = false;
};

// 중요도·밀도 볼륨 하나다(형상은 world).
struct VolumeRecord {
    LightBakeKey key;
    VolumeShape shape;
    uint32 allowedMipLevelMin = 0;
    uint32 allowedMipLevelMax = 0;
    BakeTargetLevel level;
};

// portal 하나다.
struct PortalRecord {
    LightBakeKey key;
    Mat4d world;
};

// 하늘 광원 후보 하나다(키가 가장 작은 것을 쓴다 — IGN029).
struct SkyRecord {
    explicit SkyRecord(Allocator& allocator) noexcept : sky(allocator) {
    }

    SkyRecord(SkyRecord&&) noexcept = default;
    SkyRecord& operator=(SkyRecord&&) noexcept = default;

    ObjectHandle component{};
    BakeSky sky;
    // 하늘 cube를 쓸 수 있는지다(거짓이면 Error 진단을 이미 냈다).
    bool usable = false;
    // SpecifiedCubemap 원본 cube 에셋, Z축 회전(도), 목표 한 변(texel)이다(텍스처 풀기가 쓴다).
    AssetId cubemap;
    float cubemapAngle = 0.0f;
    uint32 cubemapResolution = 0;
    // CapturedScene이다. 아래는 그때만 쓴다(14.12.3절): 위치(world), 이보다 가까운 것을 찍지 않는
    // 거리(cm), 표면의 발광만 찍는지다.
    bool isCaptured = false;
    Vec3d position;
    double distanceThreshold = 0.0;
    bool emissiveOnly = false;
    // 구름 sky AO 칸(FillRenderCloudAmbientOcclusion)과 present만 채운다.
    render::RenderSkyLightDesc cloudOcclusion;
};

inline constexpr uint32 NoMaterialTranslation = NumericLimits<uint32>::Max();
// 하늘에 찍는 sky 재질이 아닌 조합의 MaterialRecord::skyMaterial 값이다.
inline constexpr uint32 NoSkyMaterial = NumericLimits<uint32>::Max();

// IGN034 detail이다: 아래 32 bit가 이유, 위 32 bit가 원인 진단이다(없으면 0).
constexpr uint64 MaterialTextureFailureDetail(uint64 reason, AssetDiagnosticCode cause) noexcept {
    return reason | (static_cast<uint64>(cause) << DiagnosticCauseShift);
}

// 머티리얼 조합 하나다(BakeMaterialCombo — material 순, 14.9.1절).
struct MaterialRecord : MaterialBuild {
    explicit MaterialRecord(Allocator& allocator) noexcept : MaterialBuild(allocator) {
    }

    MaterialRecord(MaterialRecord&&) noexcept = default;
    MaterialRecord& operator=(MaterialRecord&&) noexcept = default;

    AssetId material;
    // BakeExtractCache::materials의 키다(보관이 있을 때만).
    ContentHash buildKey{};
    // 인스턴스 공간에서 평가하는 채널이다(표면 용도만 — 14.9.11절).
    BakeSurfaceChannelUse instanceChannels;
    // ExtractState::translations 번호다(NoMaterialTranslation = 열기·조립 실패로 번역 없음).
    uint32 translation = NoMaterialTranslation;
    // 이 조합을 쓰는 인스턴스 컴포넌트 가운데 굽기 키가 가장 작은 것이다(진단 object).
    ObjectHandle firstUser{};
    LightBakeKey firstUserKey;
    // 라이트맵 할당 없는 사용자가 있다(인스턴스 공간 채널은 정점 평가 — IGD44). 하늘 전용 사용자는
    // 굽는 사용자가 없을 때만 센다(진단의 object가 firstUser다).
    bool vertexUser = false;
    // 하늘 capture에 보이는 인스턴스가 쓴다.
    bool inSkyCapture = false;
    // 하늘로 다룰 수 있는 재질이다(IsBakeSkyMaterial — 14.14.1절). sky 재질인지는 이 칸으로만
    // 묻는다.
    bool isSky = false;
    // 하늘을 찍을 때 점마다 평가하는 기록의 ExtractState::skyMaterials 번호다. 있으면 하늘 광선에
    // 이 조합은 하늘이다(14.14.6절).
    uint32 skyMaterial = NoSkyMaterial;
    // 레벨 지문에 드는 머티리얼 요약이다(표면 단계가 계획을 만든 뒤 채운다 — 14.9.10절).
    ContentHash digest{};
};

struct ExtractState {
    ExtractState(ExtractGameLane& extractLane, const BakeExtractOptions& extractOptions,
                 Allocator& extractAllocator) noexcept
        : lane(extractLane), profile(*extractOptions.profile), scheduler(extractOptions.scheduler),
          allocator(extractAllocator), meshes(extractAllocator), meshIndex(extractAllocator),
          meshComponents(extractAllocator), instances(extractAllocator), lights(extractAllocator),
          skyOnlyLights(extractAllocator), directionals(extractAllocator),
          atmospheres(extractAllocator), fogs(extractAllocator), clouds(extractAllocator),
          cloudMaterial(extractAllocator), skyMeshes(extractAllocator),
          skySkipped(extractAllocator), savedGroups(extractAllocator),
          savedGroupAssets(extractAllocator), importanceVolumes(extractAllocator),
          densityVolumes(extractAllocator), portals(extractAllocator), skies(extractAllocator),
          levels(extractAllocator), materials(extractAllocator), skyMaterials(extractAllocator),
          translations(extractAllocator), materialTextureChecks(extractAllocator),
          materialTextures(extractAllocator), materialTextureDigests(extractAllocator),
          diagnostics(extractAllocator), formats(extractOptions.formats),
          instanceOrder(extractAllocator), textureWorkingBytes(extractOptions.textureWorkingBytes),
          surfaceWorkingBytes(extractOptions.surfaceWorkingBytes), nuggets(extractOptions.nuggets),
          evaluateSurfaces(extractOptions.evaluateSurfaces), cancel(extractOptions.cancel),
          savedInstances(extractOptions.savedInstances), cache(extractOptions.cache),
          usedAssets(extractAllocator) {
    }

    // 고른 하늘이 CapturedScene인지다(SelectSky 뒤).
    bool CapturesSky() const noexcept {
        return !skies.IsEmpty() && skies[0].isCaptured && skies[0].usable;
    }

    // Static sky light가 찍는 하늘인지다. 그 하늘은 시간이 0이라 시간을 읽는 재질도 정확하다.
    bool CapturesStaticSky() const noexcept {
        return CapturesSky() && skies[0].sky.mobility == BakeLightMobility::Static;
    }

    // 굽지 않는 물체가 찍는 하늘에 보일 수 있는지다. Static sky light의 하늘은 Static 물체만 본다
    // (UE bStaticSceneOnly).
    bool CapturesUnbaked(bool isStatic) const noexcept {
        return CapturesSky() && (isStatic || !CapturesStaticSky());
    }

    // World와 에디터 패키지는 이것으로만 만진다(14.20.9절 IG-V6a).
    ExtractGameLane& lane;
    const TargetProfile& profile;
    WorkerScheduler* scheduler = nullptr;
    Allocator& allocator;
    BakeSceneSettings settings;
    // 메시 에셋(처음 만난 순서)과 에셋 id → 번호다.
    Array<MeshAsset> meshes;
    HashMap<Guid, uint32> meshIndex;
    Array<MeshComponent> meshComponents;
    Array<InstanceRecord> instances;
    Array<LightRecord> lights;
    // 굽지 않지만 하늘에 보이는 먼 표면을 비추는 광원(Movable)이다.
    Array<LightRecord> skyOnlyLights;
    // 렌더 장면의 directional과 매질 후보다. 고른 결과가 atmosphere부터다: 대기와 안개(없으면
    // present 거짓), 대기 광원 둘과 안개의 방향광(없으면 null, directionals의 원소)이다.
    Array<DirectionalRecord> directionals;
    Array<AtmosphereRecord> atmospheres;
    Array<FogRecord> fogs;
    Array<CloudRecord> clouds;
    render::RenderSkyAtmosphereDesc atmosphere;
    render::RenderHeightFogDesc fog;
    // 하늘에 넣는 구름이다. present면 cloudMaterial이 그 머티리얼이다. 머티리얼 단계가 Volume
    // 도메인이 아닌 것을 뺀다. 조합 번호가 밀리지 않도록 materials에 넣지 않는다(14.13.3절).
    render::RenderVolumetricCloudDesc cloud;
    MaterialRecord cloudMaterial;
    const DirectionalRecord* atmosphereSuns[render::RenderAtmosphereLightCount] = {};
    const DirectionalRecord* fogSun = nullptr;
    // sky 재질이 읽는 주 directional이다(없으면 null). 안개의 방향광과 고르는 규칙이 다르다
    // (14.14.4절).
    const DirectionalRecord* mainDirectional = nullptr;
    // 하늘을 고르기 전에 모은 하늘 전용 후보다(CollectSkyCapture가 정하고 비운다).
    Array<SkyMeshCandidate> skyMeshes;
    Array<SkySkippedPrimitive> skySkipped;
    // 순회가 적은 저장한 인스턴스의 묶음과(ReadSavedInstances가 쓰고 비운다), 그것을 얻으려고 본
    // 에셋이다(겹치지 않음).
    Array<SavedGroupRecord> savedGroups;
    Array<AssetId> savedGroupAssets;
    Array<VolumeRecord> importanceVolumes;
    Array<VolumeRecord> densityVolumes;
    Array<PortalRecord> portals;
    Array<SkyRecord> skies;
    Array<TargetLevelRecord> levels;
    // 머티리얼 조합(material 순)과 번역(처음 만든 순)이다.
    Array<MaterialRecord> materials;
    // 하늘에 찍는 sky 재질을 하늘 용도로 번역한 기록이다(조합 순). 표면으로 구운 값은 조합에 따로
    // 있다(14.14.6절).
    Array<MaterialRecord> skyMaterials;
    Array<UniquePtr<MaterialTranslationRecord>> translations;
    // 머티리얼이 읽는 텍스처의 검사다(처음 닿은 순 — 텍스처마다 하나).
    Array<MaterialTextureCheck> materialTextureChecks;
    // 그 가운데 검사할 수 있던 것의 결과다. byte는 없다: 표본이 필요한 표면을 굽을 때 빌드한다
    // (결정 IGD58).
    Array<bake_texture::BakeTextureSource> materialTextures;
    // 같은 번호의 텍스처 해시다(TextureInputDigest). 쓸 수 없는 텍스처는 빈 해시다.
    Array<ContentHash> materialTextureDigests;
    Array<PendingDiagnostic> diagnostics;
    // 셰이더 형식 정의 사실 표다(추출 인자).
    Span<const shader::ShaderFormatFacts> formats;
    // 장면 인스턴스 번호마다의 instances 번호다(조립이 정한 정렬 순서 — 표면 단계가 장면
    // 인스턴스에서 기록을 찾는다).
    Array<uint32> instanceOrder;
    // 굽기 번역 대상의 view 값이다(ResolveMaterials가 채운다 — gridSide는 표면마다 다르다).
    bake_material::BakeSupplyView bakeView;
    // 표면 단계가 한 번에 쓰는 작업 자료의 상한이다(추출 인자).
    uint64 textureWorkingBytes = 0;
    uint64 surfaceWorkingBytes = 0;
    // 표면 캐시다(추출 인자 — null이면 없음)와 표면 단계의 통계다.
    NuggetCache* nuggets = nullptr;
    BakeSurfaceStats surfaceStats;
    // 거짓이면 표면을 평가하지 않는다(추출 인자 — 지문만 필요할 때).
    bool evaluateSurfaces = true;
    CancelToken cancel;
    // 하늘 capture의 BVH 메모리 상한이다(0이면 물리 메모리의 절반 — WorldSettings 값).
    uint32 cpuMemoryBudgetMiB = 0;
    // 저장한 인스턴스를 내는 소스의 표다(추출 인자 — null이면 없음).
    const SavedInstanceSourceRegistry* savedInstances = nullptr;
    // 추출 사이에 간직하는 것이다(추출 인자 — null이면 없음). 그것을 쓰면서 기댄 에셋이
    // usedAssets다.
    BakeExtractCache* cache = nullptr;
    Array<AssetId> usedAssets;
    // 쓰는 에셋을 읽지 못한 까닭에 잠깐의 것이 있다(BakeExtractResult::hasPassingFailure).
    bool hasPassingFailure = false;
};

// 섹션의 머티리얼이다: 컴포넌트 override → 메시 슬롯 머티리얼 → 엔진 기본 머티리얼(렌더러와 같은
// 대체 — 진단 없음, ExtractAssemble.cpp).
AssetId SectionMaterial(const MeshComponent& component, const MeshAsset& mesh,
                        uint32 slot) noexcept;

// 진단을 더한다. object가 null이면 객체 없는 진단이다.
Result<void> AddDiagnostic(ExtractState& state, IgnisDiagnosticCode code,
                           IgnisDiagnosticSeverity severity, ObjectHandle object,
                           const LightBakeKey& objectKey, uint64 detail) noexcept;

// 모은 진단에 Error가 있는지다(막힌 장면).
bool HasError(const ExtractState& state) noexcept;

// 조합 진단을 더한다(object = 조합의 첫 사용자, asset = 조합 머티리얼 — 14.9.8절,
// ExtractMaterials.cpp). node는 원인 그래프 노드다(없으면 빈 값).
Result<void> AddMaterialDiagnostic(ExtractState& state, const MaterialRecord& record,
                                   IgnisDiagnosticCode code, IgnisDiagnosticSeverity severity,
                                   uint64 detail, Guid node) noexcept;

// World의 모든 Level(파괴 대기 제외)을 훑어 메시 컴포넌트·광원·하늘·볼륨·portal snapshot을
// 모은다(ExtractWorld.cpp). buildLevels는 굽기 집합이다(비면 전부).
Result<void> CollectWorld(ExtractState& state, Span<const ObjectHandle> buildLevels) noexcept;

// 메시 에셋을 열고 빌드한 뒤 라이트맵 조건을 판정해 인스턴스를 만든다(ExtractMeshes.cpp).
Result<void> ResolveMeshes(ExtractState& state) noexcept;

// 하늘 후보에서 하나를 고른다(키가 가장 작은 것 — 나머지마다 IGN029, ExtractLights.cpp).
Result<void> SelectSky(ExtractState& state) noexcept;

// 대기·안개·구름을 하나씩 고르고(나머지마다 IGN037) 렌더러와 같은 규칙으로 대기 태양과 안개의
// 방향광을 고른다(ExtractSkyMedia.cpp — 14.12.4절). SelectSky 뒤에 부른다.
Result<void> SelectSkyMedia(ExtractState& state) noexcept;

// CapturedScene이면 하늘에만 보이는 컴포넌트를 메시 목록에 더하고, 쓰지 않는 하늘 전용 광원을 뺀다
// (ExtractSkyTargets.cpp — 14.12.5절). ResolveMeshes 앞에 부른다.
Result<void> CollectSkyCapture(ExtractState& state) noexcept;

// 대기가 있으면 대기 태양의 색에 지면 투과율을 곱한다(결정 IGD79, ExtractSkyMedia.cpp).
Result<void> ApplyAtmosphere(ExtractState& state) noexcept;

// 고른 하늘의 cube와 광원의 IES·source texture를 열어 선형으로 풀고 하늘은 목표 해상도로 다시
// 표본한다 (ExtractTextures.cpp — 14.8.4절 텍스처 풀기). 못 쓰는 텍스처는 IGN030, 원본 없음은
// IGN023이다.
Result<void> ResolveTextures(ExtractState& state) noexcept;

// 인스턴스가 쓰는 머티리얼 조합을 모아 lightBake 대상으로 번역하고 상태 검사·공간 판정을 한다
// (ExtractMaterials.cpp — 14.9.1절). 실패는 IGN033·IGN005, 근사는 IGN021이다.
Result<void> ResolveMaterials(ExtractState& state) noexcept;

// 조합마다 굽기가 닿는 텍스처를 검사해 slot의 검사 결과 번호와 크기를
// 채운다(ExtractMaterialTextures.cpp — 14.9.4절 "검사"). 텍스처마다 한 번 열고 빌드하지 않는다. 쓸
// 수 없는 텍스처는 IGN034, 원본 없음은 IGN023이다.
Result<void> ResolveMaterialTextures(ExtractState& state) noexcept;

// 조합의 상수 블록을 평가한다(ExtractMaterialConstants.cpp — ResolveMaterialTextures 뒤). record는
// 값과 번역이 있어야 한다. 오류: 할당 실패, 평가 계약 위반(부르는 쪽이 IGN033을 낸다).
Result<void> EvaluateMaterialConstants(ExtractState& state, MaterialRecord& record) noexcept;

// 원점을 정하고 정렬·번호를 매겨 out.scene(표면은 빼고)과 대상 Level을 채우고 장면 단위 진단을
// 더한다(ExtractAssemble.cpp).
Result<void> AssembleScene(ExtractState& state, BakeExtractResult& out) noexcept;

// 머티리얼 조합과 인스턴스 공간 section의 표면을 평가해 scene.materialSurfaces·instanceSurfaces를
// 채운다(ExtractSurfaces.cpp — 14.9.5·14.9.9절). AssembleScene 뒤에 부른다. Error 진단이 이미
// 있으면 평가하지 않고, 여기서 생기면 두 배열을 비운다. 평가 실패는 IGN033, 텍스처 실패는 IGN034다.
// state.nuggets가 있으면 표면마다 먼저 찾고, 평가한 것은 넣는다. 조합마다 레벨 지문의 머티리얼
// 요약(MaterialRecord::digest)도 만든다. state.evaluateSurfaces가 거짓이면 표면 자리와 요약까지만
// 만든다(채널이 빈다).
Result<void> BakeSurfaces(ExtractState& state, BakeScene& scene) noexcept;

// CapturedScene 하늘의 cube를 계산해 out.scene.sky에 담는다(ExtractSkyCapture.cpp
// — 14.12.4·14.12.5절). 하늘에 아무것도 없으면 IGN035다. BakeSurfaces 뒤에 부른다. Error 진단이
// 있거나 state.evaluateSurfaces가 거짓이면 cube를 만들지 않는다.
Result<void> CaptureSky(ExtractState& state, BakeExtractResult& out) noexcept;

// 하늘 전용 인스턴스와 그것만 쓰던 메시·조합·표면을 장면에서 뺀다(ExtractSkyRemoval.cpp —
// 14.12.5절). FingerprintLevels 뒤에 부른다.
Result<void> RemoveSkyOnly(ExtractState& state, BakeExtractResult& out) noexcept;

// 레벨 지문과 bakedLevels·bakedLevelInstances를 채운다(ExtractFingerprints.cpp — 14.9.10절).
// BakeSurfaces 뒤에 부른다. Error 진단이 있으면 항목 지문도 비운다(막힌 장면은 게시하지 않는다).
Result<void> FingerprintLevels(ExtractState& state, BakeExtractResult& out) noexcept;

// 모은 진단을 정렬해 out.diagnostics에 옮기고 상태를 정한다(ExtractAssemble.cpp). 마지막 단계다.
Result<void> AssembleDiagnostics(ExtractState& state, BakeExtractResult& out) noexcept;

} // namespace rocks::bake_extract
