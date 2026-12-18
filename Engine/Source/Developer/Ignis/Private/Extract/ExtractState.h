#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Guid.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/VolumeShape.h>
#include <Core/Optional.h>
#include <Ignis/BakeDiagnostic.h>
#include <Core/Result.h>
#include <Ignis/BakeExtractOptions.h>
#include <Ignis/BakeExtractResult.h>
#include <Ignis/BakeTargetLevel.h>
#include <IgnisCore/Scene/BakeScene.h>
#include <MeshTools/LightmapUvCheck.h>
#include <MeshTools/StaticMeshBuilder.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <World/Primitives/LightmapType.h>

// 굽기 장면 추출의 내부 상태다(Docs/Design/Ignis 14.8.4절). World 순회가 snapshot을 모으고, 메시
// 단계가 메시를 빌드·검사하고, 조립 단계가 원점·정렬·번호를 정해 BakeScene을 채운다.
namespace rocks {

class EditorPackageSet;
class World;
class WorkerScheduler;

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
    // 광원 컴포넌트(텍스처 진단의 object)와 IES 텍스처 에셋이다(빈 값 = IES 없음).
    ObjectHandle component{};
    AssetId ies;
    // IES 방향 테이블을 담는지다(국소 광원만 — Directional은 밝기만, 14.8.4절).
    bool iesTable = false;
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

struct ExtractState {
    ExtractState(World& extractWorld, const BakeExtractOptions& extractOptions,
                 Allocator& extractAllocator) noexcept
        : world(extractWorld), packages(*extractOptions.packages), profile(*extractOptions.profile),
          scheduler(extractOptions.scheduler), allocator(extractAllocator),
          meshes(extractAllocator), meshIndex(extractAllocator), meshComponents(extractAllocator),
          instances(extractAllocator), lights(extractAllocator),
          importanceVolumes(extractAllocator), densityVolumes(extractAllocator),
          portals(extractAllocator), skies(extractAllocator), diagnostics(extractAllocator) {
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
    Array<VolumeRecord> importanceVolumes;
    Array<VolumeRecord> densityVolumes;
    Array<PortalRecord> portals;
    Array<SkyRecord> skies;
    Array<PendingDiagnostic> diagnostics;
};

// 진단을 더한다. object가 null이면 객체 없는 진단이다.
Result<void> AddDiagnostic(ExtractState& state, IgnisDiagnosticCode code,
                           IgnisDiagnosticSeverity severity, ObjectHandle object,
                           const LightBakeKey& objectKey, uint64 detail) noexcept;

// World의 모든 Level(파괴 대기 제외)을 훑어 메시 컴포넌트·광원·하늘·볼륨·portal snapshot을
// 모은다(ExtractWorld.cpp). buildLevels는 굽기 집합이다(비면 전부).
Result<void> CollectWorld(ExtractState& state, Span<const ObjectHandle> buildLevels) noexcept;

// 메시 에셋을 열고 빌드한 뒤 라이트맵 조건을 판정해 인스턴스를 만든다(ExtractMeshes.cpp).
Result<void> ResolveMeshes(ExtractState& state) noexcept;

// 하늘 후보에서 하나를 고른다(키가 가장 작은 것 — 나머지마다 IGN029, ExtractLights.cpp).
Result<void> SelectSky(ExtractState& state) noexcept;

// 고른 하늘의 cube와 광원 IES 텍스처를 열어 선형으로 풀고 하늘은 목표 해상도로 다시 표본한다
// (ExtractTextures.cpp — 14.8.4절 텍스처 풀기). 못 쓰는 텍스처는 IGN030, 원본 없음은 IGN023이다.
Result<void> ResolveTextures(ExtractState& state) noexcept;

// 원점을 정하고 정렬·번호를 매겨 out을 채운다(ExtractAssemble.cpp).
Result<void> Assemble(ExtractState& state, BakeExtractResult& out) noexcept;

} // namespace rocks::bake_extract
