#pragma once

#include "../Material/BakeMaterialScan.h"
#include "../Material/BakeMaterialValues.h"
#include "../Material/BakeSupplyView.h"
#include "../Texture/BakeTextureSource.h"

#include <AssetRuntime/AssetDiagnostic.h>
#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Guid.h>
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
#include <Material/MaterialLightBakeSettings.h>
#include <MaterialCompiler/MaterialTranslation.h>
#include <MaterialSchema/MaterialTraitsDesc.h>
#include <MeshTools/LightmapUvCheck.h>
#include <MeshTools/StaticMeshBuilder.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <RenderData/RenderLightDesc.h>
#include <World/Lights/LightProfileBrightness.h>
#include <World/Primitives/LightmapType.h>

// 굽기 장면 추출의 내부 상태다(Docs/Design/Ignis 14.8.4절). World 순회가 snapshot을 모으고, 메시
// 단계가 메시를 빌드·검사하고, 조립 단계가 원점·정렬·번호를 정해 BakeScene을 채운다.
namespace rocks {

class EditorPackageSet;
class NuggetCache;
class World;
class WorkerScheduler;

namespace shader {

struct ShaderFormatFacts;

} // namespace shader

} // namespace rocks

namespace rocks::bake_extract {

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

// 컴포넌트가 쓰는 메시 에셋 하나다(메시 에셋마다 한 번 빌드·검사한다).
struct MeshAsset {
    explicit MeshAsset(Allocator& allocator) noexcept
        : lods(allocator), slotMaterials(allocator), checks(allocator), checkNeeded(allocator),
          lodMismatch(allocator) {
    }

    MeshAsset(MeshAsset&&) noexcept = default;
    MeshAsset& operator=(MeshAsset&&) noexcept = default;

    AssetId asset;
    // 굽기 모양 키다(빌드했으면 있다 — 인스턴스 지문의 재료, 14.9.10절).
    ContentHash shapeKey{};
    // 빌드했다. 거짓이면 failure가 IGN032 detail이다(1 열기, 2 빌드).
    bool usable = false;
    uint64 failure = 0;
    // 쿠킹 LOD 순서의 굽기 LOD 빌드 결과다.
    Array<StaticMeshBuildResult> lods;
    // 메시 슬롯 머티리얼이다(빈 값 = 슬롯에 머티리얼 없음).
    Array<AssetId> slotMaterials;
    // 제약을 적용한 메시 라이트맵 해상도·좌표 번호와 바뀐 칸 bit(IGN031 detail)다.
    int32 resolution = 0;
    uint32 lightmapChannel = 0;
    uint64 adjusted = 0;
    // LOD들이 LOD 0의 정적 조명을 나눠 쓰는지다(StaticMeshLodsShareStaticLighting).
    bool shareLods = true;
    // LOD마다 라이트맵 UV 검사 결과와 검사가 필요한지(라이트맵을 받을 수 있는 인스턴스가 있음)다.
    Array<LightmapUvCheck> checks;
    Array<uint8> checkNeeded;
    // LOD마다 LOD 0과 UV가 맞지 않는지다(공유 LOD — IGN009).
    Array<uint8> lodMismatch;
    // 이 메시를 쓰는 컴포넌트 가운데 굽기 키가 가장 작은 것이다(메시 단위 진단의 object).
    ObjectHandle firstUser{};
    LightBakeKey firstUserKey;
    bool hasUser = false;
    // ISM이 아닌 사용자 가운데 키가 가장 작은 것이다(메시 단위 라이트맵 진단 IGN003·IGN009·IGN031의
    // object — ISM은 할당이 없어 후보가 아니다, IG3e1).
    ObjectHandle firstLightmapUser{};
    LightBakeKey firstLightmapUserKey;
    bool hasLightmapUser = false;
};

// 정적 메시 컴포넌트 snapshot이다(게임 스레드에서 값만 모은다).
struct MeshComponent {
    explicit MeshComponent(Allocator& allocator) noexcept
        : overrides(allocator), instanceWorlds(allocator) {
    }

    MeshComponent(MeshComponent&&) noexcept = default;
    MeshComponent& operator=(MeshComponent&&) noexcept = default;

    ObjectHandle component{};
    LightBakeKey key;
    // ExtractState::meshes 번호다.
    uint32 mesh = 0;
    Mat4d world;
    // Actor의 world 위치다(머티리얼 ActorPosition 값).
    Vec3d actorPosition;
    // 컴포넌트 값에서 정해지는 플래그(그림자·양면·emissive·행렬식)다.
    uint32 flags = 0;
    float diffuseBoost = 1.0f;
    float emissiveBoost = 1.0f;
    LightmapType lightmapType = LightmapType::Default;
    bool overridesResolution = false;
    int32 overriddenResolution = 0;
    // 굽기 집합 Level의 컴포넌트인지다.
    bool inBuildSet = true;
    // 슬롯마다 컴포넌트 override 머티리얼이다(빈 값 = override 없음).
    Array<AssetId> overrides;
    BakeTargetLevel level;
    // ISM(IG3e1)이면 참이고 인스턴스마다 world 행렬(인스턴스 지역 × 컴포넌트 — 행 벡터)이다.
    bool instanced = false;
    Array<Mat4d> instanceWorlds;
};

// 인스턴스 subIndex의 world 행렬이다(ISM은 그 인스턴스의 행렬, 아니면 컴포넌트 행렬).
inline const Mat4d& InstanceWorld(const MeshComponent& component, uint32 subIndex) noexcept {
    return component.instanced ? component.instanceWorlds[subIndex] : component.world;
}

// 인스턴스 하나다(정렬 전 — 할당 판정이 끝난 값).
struct InstanceRecord {
    LightBakeKey key;
    uint32 subIndex = 0;
    // ExtractState::meshComponents 번호와 LOD다.
    uint32 component = 0;
    uint32 lod = 0;
    uint32 flags = 0;
    // 라이트맵 해상도다(0 = 할당 없음).
    uint32 resolution = 0;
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

// 대기 태양 후보 하나다. Movable도 후보다: 렌더러가 고르는 대상과 같아야 구운 해와 실시간 해의
// 색이 맞는다.
struct AtmosphereSunRecord {
    // 굽지 않는 광원의 light 값이다.
    static constexpr uint32 NotBaked = NumericLimits<uint32>::Max();

    // 종류·방향·색·태양 번호만 채운다.
    render::RenderLightDesc desc;
    // ExtractState::lights의 번호다.
    uint32 light = NotBaked;
};

// 순회한 Level 하나다(편입 순서).
struct TargetLevelRecord {
    BakeTargetLevel target;
    bool main = false;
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
};

// 머티리얼 번역 하나다(같은 variantHash 조합이 나눈다 — 14.9.1절). IG4a2 해석기가 모듈을
// 평가한다.
struct MaterialTranslationRecord {
    explicit MaterialTranslationRecord(Allocator& allocator) noexcept
        : translation(allocator), scan(allocator) {
    }

    ContentHash variantHash;
    material::MaterialTranslation translation;
    // 번역·상태 검사가 Error 없이 끝났다(거짓이면 평가하지 않는다).
    bool usable = false;
    // 훑기 결과다: 공간, 처음 닿은 근사 값(IGN021)·profile 연산·미분 값(정점 평가면 근사).
    bake_material::BakeMaterialScan scan;
};

inline constexpr uint32 NoMaterialTranslation = NumericLimits<uint32>::Max();

// 머티리얼 진단 detail 가운데 두 단계가 함께 쓰는 값이다(14.9.8절): IGN033 계약 위반, IGN034 읽기·
// 빌드 실패.
inline constexpr uint64 MaterialContractViolation = 3;
inline constexpr uint64 MaterialTextureCannotBuild = 3;

// IGN034 detail이다: 아래 32 bit가 이유, 위 32 bit가 원인 진단이다(없으면 0).
constexpr uint64 MaterialTextureFailureDetail(uint64 reason, AssetDiagnosticCode cause) noexcept {
    constexpr uint32 CauseShift = 32;
    return reason | (static_cast<uint64>(cause) << CauseShift);
}

// 머티리얼 조합 하나다(BakeMaterialCombo — material 순, 14.9.1절).
struct MaterialRecord {
    AssetId material;
    // 실제로 번역·평가하는 머티리얼이다. 보통 material이고, 메시에 그릴 수 없는 도메인(decal·UI
    // 등)이면 엔진 기본 머티리얼이다(렌더러 ChooseSectionMaterial과 같은 대체 — 14.9.9절 "도메인").
    AssetId evaluated;
    // evaluated의 유효 속성과 유효 굽기 설정이다(번역 준비 자료는 조합마다 다시 쓰여 사본을 둔다).
    material::MaterialTraitsDesc traits;
    MaterialLightBakeSettings lightBake;
    // Volume 도메인이다: 표면이 없어 번역·평가하지 않는다(transmission 1, emissive 0).
    bool volume = false;
    ContentHash variantHash;
    BakeMaterialSpace space = BakeMaterialSpace::Material;
    // ExtractState::translations 번호다(NoMaterialTranslation = 열기·조립 실패로 번역 없음).
    uint32 translation = NoMaterialTranslation;
    // 이 조합을 쓰는 인스턴스 컴포넌트 가운데 굽기 키가 가장 작은 것이다(진단 object).
    ObjectHandle firstUser{};
    LightBakeKey firstUserKey;
    // 라이트맵 할당 없는 사용자가 있다(인스턴스 공간이면 정점 평가 — IGD44).
    bool vertexUser = false;
    // 이 조합의 파라미터·텍스처·컬렉션 값이다(IG4a3b — 번역과 달리 나눠 쓰지 않는다). null이면
    // 평가할 수 없다(번역을 못 쓰거나 값 만들기 실패 — 진단을 이미 냈다).
    UniquePtr<bake_material::BakeMaterialValues> values;
    // 레벨 지문에 드는 머티리얼 요약이다(표면 단계가 계획을 만든 뒤 채운다 — 14.9.10절).
    ContentHash digest{};
};

struct ExtractState {
    ExtractState(World& extractWorld, const BakeExtractOptions& extractOptions,
                 Allocator& extractAllocator) noexcept
        : world(extractWorld), packages(*extractOptions.packages), profile(*extractOptions.profile),
          scheduler(extractOptions.scheduler), allocator(extractAllocator),
          meshes(extractAllocator), meshIndex(extractAllocator), meshComponents(extractAllocator),
          instances(extractAllocator), lights(extractAllocator), suns(extractAllocator),
          importanceVolumes(extractAllocator), densityVolumes(extractAllocator),
          portals(extractAllocator), skies(extractAllocator), levels(extractAllocator),
          materials(extractAllocator), translations(extractAllocator),
          materialTextures(extractAllocator), diagnostics(extractAllocator),
          formats(extractOptions.formats), instanceOrder(extractAllocator),
          textureWorkingBytes(extractOptions.textureWorkingBytes),
          surfaceWorkingBytes(extractOptions.surfaceWorkingBytes), nuggets(extractOptions.nuggets),
          evaluateSurfaces(extractOptions.evaluateSurfaces) {
    }

    World& world;
    EditorPackageSet& packages;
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
    // 대기 태양 후보(순회 순)와 대기다. 대기가 여럿이면 마지막 것이다(렌더러와 같다).
    Array<AtmosphereSunRecord> suns;
    render::RenderSkyAtmosphereDesc atmosphere;
    Array<VolumeRecord> importanceVolumes;
    Array<VolumeRecord> densityVolumes;
    Array<PortalRecord> portals;
    Array<SkyRecord> skies;
    Array<TargetLevelRecord> levels;
    // 머티리얼 조합(material 순)과 번역(처음 만든 순)이다.
    Array<MaterialRecord> materials;
    Array<UniquePtr<MaterialTranslationRecord>> translations;
    // 머티리얼이 읽는 텍스처의 검사 결과다(처음 닿은 순 — 텍스처마다 하나). byte는 없다: 표본이
    // 필요한 표면을 굽을 때 빌드한다(결정 IGD58).
    Array<bake_texture::BakeTextureSource> materialTextures;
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

// 대기가 있으면 렌더러와 같은 규칙으로 대기 태양을 골라 색에 지면 투과율을 곱한다(결정 IGD79,
// ExtractAtmosphere.cpp).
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

// 레벨 지문과 bakedLevels·bakedLevelInstances를 채운다(ExtractFingerprints.cpp — 14.9.10절).
// BakeSurfaces 뒤에 부른다. Error 진단이 있으면 항목 지문도 비운다(막힌 장면은 게시하지 않는다).
Result<void> FingerprintLevels(ExtractState& state, BakeExtractResult& out) noexcept;

// 모은 진단을 정렬해 out.diagnostics에 옮기고 상태를 정한다(ExtractAssemble.cpp). 마지막 단계다.
Result<void> AssembleDiagnostics(ExtractState& state, BakeExtractResult& out) noexcept;

} // namespace rocks::bake_extract
