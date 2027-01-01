#include "PlumeSpriteBatchSupport.h"

#include <AssetRuntime/AssetManager.h>
#include <AssetRuntime/Tests/AssetTestSupport.h>
#include <Object/ObjectRegistry.h>
#include <Plume/PlumeMeshEntrySettings.h>
#include <Plume/PlumeMeshLodMode.h>
#include <Plume/PlumeMeshRenderInfo.h>
#include <Plume/PlumeMeshRenderInfoLookup.h>
#include <Plume/PlumeMeshRendererProperties.generated.h>
#include <Plume/PlumeMeshRendererProperties.h>
#include <Plume/PlumeMeshSlotMaterial.h>
#include <Plume/PlumeModule.h>
#include <Plume/PlumeSystem.generated.h>
#include <PlumeRender/PlumeRenderAssetLookup.h>
#include <TestSupport/Test.h>

// PU7e4b Mesh 렌더러 자원 묶음 시험이다(Docs/Design/Plume/10-Renderers/
// 10.21-Pu7eRenderConnection.ko.md 10.21.5·10.21.11절): 원소마다 슬롯 전부의 섹션 머티리얼 칸과
// LOD마다 메시 칸, 값이 그대로면 다시 풀지 않음, 메시가 사라지면 다시 풀어 묶음을 바꿈, 빠진
// 원소가 있으면 tick마다 다시 풂, 앞 목록 규칙(다 정해진 묶음은 넘기고 옛 묶음을 보여 주는 동안은
// 그대로), lease 오류는 에셋마다 Warning 한 번.
namespace plume_mesh_resource_tests_file {

using namespace rocks;
using namespace rocks::plume_sprite_batch_test;

namespace {

constexpr int32 MeshSpawnPerTick = 2;
constexpr uint64 MeshFakeRegistry = 0x504c4d5348ull;
constexpr ObjectHandle RockMesh{MeshFakeRegistry, 1, 1};
constexpr ObjectHandle TreeMesh{MeshFakeRegistry, 2, 1};
constexpr ObjectHandle RockMaterial{MeshFakeRegistry, 3, 1};
constexpr ObjectHandle TreeMaterial{MeshFakeRegistry, 4, 1};
constexpr ObjectHandle BarkMaterial{MeshFakeRegistry, 5, 1};
constexpr AssetId RockAsset{Guid{0x504c4d5348000000ull, 1}};
constexpr AssetId TreeAsset{Guid{0x504c4d5348000000ull, 2}};
constexpr AssetId RockMaterialAsset{Guid{0x504c4d534d000000ull, 3}};
constexpr AssetId TreeMaterialAsset{Guid{0x504c4d534d000000ull, 4}};
constexpr AssetId BarkMaterialAsset{Guid{0x504c4d534d000000ull, 5}};
constexpr float RockNearScreenSize = 1.0f;
constexpr float RockFarScreenSize = 0.5f;

constexpr const char* LeaseWarning = "Plume system {System} Mesh renderer {Renderer} mesh "
                                     "{Element} was not leased ({Error}); the render cache "
                                     "requests it by asset id";

// 바꿀 수 있는 메시 정보 표다(Rock: LOD 둘·슬롯 둘 가운데 0번만 씀, Tree: LOD 하나·슬롯 하나).
struct FakeMeshInfo final : PlumeMeshRenderInfoLookup {
    Result<PlumeMeshRenderInfoStatus> Find(ObjectHandle mesh,
                                           PlumeMeshRenderInfo& out) const noexcept override {
        ++calls;
        out.Clear();
        if (mesh == RockMesh && rockFound) {
            out.lodCount = 2;
            PlumeMeshSlotMaterial used;
            used.used = true;
            used.material = RockMaterial;
            const bool filled = out.slots.TryPushBack(used) &&
                                out.slots.TryPushBack(PlumeMeshSlotMaterial{}) &&
                                out.lodScreenSizes.TryPushBack(RockNearScreenSize) &&
                                out.lodScreenSizes.TryPushBack(RockFarScreenSize);
            return filled ? Result<PlumeMeshRenderInfoStatus>::Success(
                                PlumeMeshRenderInfoStatus::Found)
                          : Result<PlumeMeshRenderInfoStatus>::Failure(ErrorCode::OutOfMemory);
        }

        if (mesh == TreeMesh) {
            out.lodCount = 1;
            PlumeMeshSlotMaterial used;
            used.used = true;
            used.material = treeMaterial;
            const bool filled =
                out.slots.TryPushBack(used) && out.lodScreenSizes.TryPushBack(RockNearScreenSize);
            return filled ? Result<PlumeMeshRenderInfoStatus>::Success(
                                PlumeMeshRenderInfoStatus::Found)
                          : Result<PlumeMeshRenderInfoStatus>::Failure(ErrorCode::OutOfMemory);
        }

        return Result<PlumeMeshRenderInfoStatus>::Success(PlumeMeshRenderInfoStatus::NotFound);
    }

    bool IsMaterial(ObjectHandle object) const noexcept override {
        return object == RockMaterial || object == TreeMaterial || object == BarkMaterial;
    }

    bool IsLiveMesh(ObjectHandle mesh) const noexcept override {
        if (mesh == RockMesh) {
            return rockFound;
        }

        return mesh == TreeMesh && !treeDead;
    }

    mutable uint32 calls = 0;
    bool rockFound = true;
    bool treeDead = false;
    ObjectHandle treeMaterial = TreeMaterial;
};

// 시험 객체를 에셋 id로 바꾸고 메시 정보는 FakeMeshInfo로 준다.
struct MeshAssetLookup final : PlumeRenderAssetLookup {
    AssetId MaterialAsset(ObjectHandle object) const noexcept override {
        if (object == RockMaterial) {
            return RockMaterialAsset;
        }

        if (object == TreeMaterial) {
            return TreeMaterialAsset;
        }

        return object == BarkMaterial ? BarkMaterialAsset : AssetId();
    }

    AssetId TextureAsset(ObjectHandle) const noexcept override {
        return AssetId();
    }

    AssetId MeshAsset(ObjectHandle object) const noexcept override {
        if (object == RockMesh) {
            return RockAsset;
        }

        return object == TreeMesh ? TreeAsset : AssetId();
    }

    // 에셋 매니저가 없는 연결처럼 빈 lease다(failLease면 매니저 오류).
    Result<AssetLease> AcquireMeshLease(AssetId) const noexcept override {
        if (failLease) {
            return Result<AssetLease>::Failure(ErrorCode::Busy);
        }

        return Result<AssetLease>::Success(AssetLease());
    }

    const PlumeMeshRenderInfoLookup& MeshInfo() const noexcept override {
        return meshInfo;
    }

    FakeMeshInfo meshInfo;
    bool failLease = false;
};

// 원소 둘을 가진 Mesh 렌더러 속성이다. 원소는 Registry로만 더할 수 있어(StructRefArray) 시험 에셋
// 환경에 만든다. 원소마다 시스템이 선언하지 않은 User 메시 이름을 주어 렌더러가 만들어지고(메시가
// 없는 렌더러는 만들지 않음) User 객체 리더도 원소 둘을 가진다(선언 없음 — Warning 뒤 번호 −1, 원소
// 메시가 쓰인다). rig보다 먼저 선언한다.
struct MeshRendererHost {
    bool Make() noexcept {
        if (!env.Ready() || !RegisterPlumeTypes(env.modules).IsOk()) {
            return false;
        }

        ObjectRegistry& registry = *env.source;
        auto made = NewPackage(registry, registry.OwnerAccess(), asset_test::FixedId(PackageId),
                               PackageKind::Editor);
        if (!made) {
            return false;
        }

        const ObjectHandle package = made.Value().Handle();
        packageRoot = Move(made.Value());
        const ObjectHandle holder =
            asset_test::Make<Asset>(registry, TypeIdOf<PlumeSystem>(), package, "");
        if (holder.IsNull()) {
            return false;
        }

        const ObjectHandle handle = asset_test::Make<Object>(
            registry, TypeIdOf<PlumeMeshRendererProperties>(), holder, "Renderer");
        renderer = asset_test::Pointer<PlumeMeshRendererProperties>(registry, handle);
        if (renderer == nullptr) {
            return false;
        }

        const bool added = asset_test::WithBorrow<PlumeMeshRendererProperties>(
            registry, handle, [&](PlumeMeshRendererProperties& owner) noexcept {
                return registry.AddElement(registry.OwnerAccess(), handle, owner.meshes).IsOk() &&
                       registry.AddElement(registry.OwnerAccess(), handle, owner.meshes).IsOk();
            });
        return added && renderer->meshes.Size() == 2 &&
               renderer->meshes[0].meshParameterBinding.name.TryAssign("User.RockMesh").IsOk() &&
               renderer->meshes[1].meshParameterBinding.name.TryAssign("User.TreeMesh").IsOk();
    }

    static constexpr uint64 PackageId = 0x9173;
    asset_test::AssetEnv env;
    RootRef<Package> packageRoot;
    PlumeMeshRendererProperties* renderer = nullptr;
};

// Begin 뒤 rig.data를 host의 Mesh 렌더러 하나(원소 Rock — PerParticle로 LOD 전부, Tree)로 만든다
// (원소 메시는 객체 참조 필드라 Registry만 쓰므로 실행 설정 사본에 직접 둔다 — 원소 수는 그대로).
bool MakeMeshData(PlumeSceneRig& rig, MeshRendererHost& host) noexcept {
    const PlumeRendererProperties* list[] = {host.renderer};
    PlumeSlotRenderers slots[1];
    slots[0].renderers = list;
    PlumeSystemRuntimeInput input = rig.source.Input();
    input.emitterRenderers = Span<const PlumeSlotRenderers>(slots, 1);
    auto made = MakePlumeSystemRuntimeData(rig.source.Compiled(), input, TestAllocator());
    if (!made || made.Value()->meshRenderers.Size() != 1) {
        return false;
    }

    PlumeMeshRendererSettings& settings = made.Value()->meshRenderers[0].settings;
    if (settings.meshes.Size() != 2) {
        return false;
    }

    const ObjectHandle meshes[] = {RockMesh, TreeMesh};
    for (usize index = 0; index < 2; ++index) {
        settings.meshes[index].mesh = meshes[index];
        settings.meshes[index].lodMode = PlumeMeshLodMode::PerParticle;
    }

    rig.data = SharedPtr<const PlumeSystemRuntimeData>(Move(made.Value()));
    return true;
}

// 효과 표현의 Mesh 렌더러 상태다.
const PlumeMeshRendererState* MeshStateOf(PlumeSceneRig& rig, ObjectHandle component) noexcept {
    const EffectSceneProxy* proxy = rig.plumeScene->FindEffect(component);
    if (proxy == nullptr || proxy->renderers.Size() != 1 ||
        proxy->renderers[0].kind != PlumeRendererKind::Mesh) {
        return nullptr;
    }

    return &proxy->renderers[0].mesh;
}

// key가 lease 없는(version null) asset의 lod 칸인가.
bool LeaselessKey(const PlumeSentMeshKey& key, AssetId asset, uint32 lod) noexcept {
    return key.asset == asset && key.lod == lod && key.version.IsNull();
}

bool Step(PlumeSceneRig& rig) noexcept {
    RenderSceneFrame frame;
    return rig.Frame(frame) && rig.Accept();
}

} // namespace

// 묶음 칸: 원소마다 슬롯 전부(쓰지 않는 슬롯은 null)와 LOD마다 메시 칸(lease가 없으면 version
// null). 값이 그대로면 다시 풀지 않는다. 메시가 사라지면 다시 풀고, 다 정해진 옛 묶음의 목록을 앞
// 목록으로 넘긴다. 빠진 원소가 있는 동안은 tick마다 다시 풀고, 장면이 옛 묶음을 보여 주는 동안 바꾼
// 묶음은 앞 목록을 그대로 둔다.
TEST(PlumeRender_MeshResourceGroups) {
    MeshAssetLookup lookup;
    MeshRendererHost host;
    REQUIRE(host.Make());
    PlumeSceneRig rig;
    rig.source.options.positions = true;
    rig.source.options.spawnInfo = true;
    rig.source.AddUserInt("User.SpawnCount", MeshSpawnPerTick);
    rig.source.AddUserInt("User.SpawnGroup", 0);
    REQUIRE((rig.Begin() && rig.Prime()));
    rig.plumeScene->SetRenderAssetLookup(&lookup);
    REQUIRE(MakeMeshData(rig, host));
    rig.resources.Ensure(RockMaterialAsset).state = MaterialRenderState::Ready;
    rig.resources.Ensure(TreeMaterialAsset).state = MaterialRenderState::Ready;
    const ObjectHandle component = rig.Spawn();
    REQUIRE(!component.IsNull());
    REQUIRE(rig.Load(component));
    REQUIRE(Step(rig));
    REQUIRE(Step(rig));

    const EffectSceneProxy* proxy = rig.plumeScene->FindEffect(component);
    REQUIRE(proxy != nullptr);
    REQUIRE(proxy->sentGroups.Size() == 1);
    const PlumeResourceGroupRange& range = proxy->sentGroups[0];
    CHECK(range.materialCount == 3);
    CHECK(range.meshCount == 3);
    CHECK(range.textureCount == 0);
    REQUIRE(proxy->sentMaterials.Size() == 3);
    CHECK(proxy->sentMaterials[0] == SceneMaterialRef(RockMaterialAsset));
    CHECK(proxy->sentMaterials[1] == SceneMaterialRef(AssetId()));
    CHECK(proxy->sentMaterials[2] == SceneMaterialRef(TreeMaterialAsset));
    REQUIRE(proxy->sentMeshes.Size() == 3);
    CHECK(LeaselessKey(proxy->sentMeshes[0], RockAsset, 0));
    CHECK(LeaselessKey(proxy->sentMeshes[1], RockAsset, 1));
    CHECK(LeaselessKey(proxy->sentMeshes[2], TreeAsset, 0));
    const PlumeMeshRendererState* mesh = MeshStateOf(rig, component);
    REQUIRE(mesh != nullptr);
    CHECK(mesh->resolved);
    CHECK(!mesh->entriesUnsent);
    REQUIRE(mesh->sentEntries.Size() == 2);
    CHECK(mesh->sentEntries[0].mesh == RockMesh);
    CHECK(mesh->sentEntries[0].lodCount == 2);
    REQUIRE(mesh->sentEntries[0].screenSizes.Size() == 2);
    CHECK(mesh->sentEntries[0].screenSizes[1] == RockFarScreenSize);
    CHECK(mesh->sentEntries[1].mesh == TreeMesh);
    // 처음 넣은 묶음은 앞 것이 없다.
    CHECK(!mesh->hasPrior);
    const RenderPrimitiveId primitive = rig.PrimitiveOf(component);
    const ParticleGroupState settled = rig.scene->ParticleGroupOf(primitive, 0);
    CHECK(settled.state == ParticleResourceState::Ready);
    CHECK(!settled.showsPrevious);

    // 값이 그대로면 다시 풀지 않는다.
    const uint32 settledCalls = lookup.meshInfo.calls;
    REQUIRE(Step(rig));
    CHECK(lookup.meshInfo.calls == settledCalls);

    // Rock이 사라지고 Tree 슬롯이 준비 중인 머티리얼로 바뀐다: 다시 풀어 묶음을 바꾸고, 다 정해진
    // 옛 묶음의 목록이 앞 목록이 된다. 장면은 새 머티리얼이 준비될 때까지 옛 묶음을 보여 준다.
    lookup.meshInfo.rockFound = false;
    lookup.meshInfo.treeMaterial = BarkMaterial;
    REQUIRE(Step(rig));
    proxy = rig.plumeScene->FindEffect(component);
    mesh = MeshStateOf(rig, component);
    REQUIRE((proxy != nullptr && mesh != nullptr));
    REQUIRE(proxy->sentMaterials.Size() == 1);
    CHECK(proxy->sentMaterials[0] == SceneMaterialRef(BarkMaterialAsset));
    REQUIRE(proxy->sentMeshes.Size() == 1);
    CHECK(LeaselessKey(proxy->sentMeshes[0], TreeAsset, 0));
    REQUIRE(mesh->sentEntries.Size() == 1);
    CHECK(mesh->sentEntries[0].sourceIndex == 1);
    CHECK(mesh->hasPrior);
    REQUIRE(mesh->priorEntries.Size() == 2);
    CHECK(mesh->priorEntries[0].mesh == RockMesh);
    REQUIRE(mesh->priorEntries[1].materials.Size() == 1);
    CHECK(mesh->priorEntries[1].materials[0] == TreeMaterial);
    CHECK(rig.scene->ParticleGroupOf(primitive, 0).showsPrevious);

    // 빠진 원소가 있는 동안은 tick마다 다시 푼다.
    const uint32 missingCalls = lookup.meshInfo.calls;
    REQUIRE(Step(rig));
    CHECK(lookup.meshInfo.calls > missingCalls);

    // 옛 묶음을 보여 주는 동안 바꾼 묶음은 앞 목록을 그대로 둔다(Rock이 돌아옴).
    lookup.meshInfo.rockFound = true;
    REQUIRE(Step(rig));
    mesh = MeshStateOf(rig, component);
    REQUIRE(mesh != nullptr);
    REQUIRE(mesh->sentEntries.Size() == 2);
    REQUIRE(mesh->sentEntries[1].materials.Size() == 1);
    CHECK(mesh->sentEntries[1].materials[0] == BarkMaterial);
    CHECK(mesh->hasPrior);
    REQUIRE(mesh->priorEntries.Size() == 2);
    CHECK(mesh->priorEntries[1].materials[0] == TreeMaterial);

    // 새 머티리얼이 준비되면 새 묶음을 보여 주고, 빠진 원소가 없으니 다시 풀지 않는다.
    rig.resources.Ensure(BarkMaterialAsset).state = MaterialRenderState::Ready;
    REQUIRE(Step(rig));
    REQUIRE(Step(rig));
    CHECK(!rig.scene->ParticleGroupOf(primitive, 0).showsPrevious);
    const uint32 readyCalls = lookup.meshInfo.calls;
    REQUIRE(Step(rig));
    CHECK(lookup.meshInfo.calls == readyCalls);

    // 앞 풀이의 메시가 더 살아 있지 않으면 다시 푼다.
    lookup.meshInfo.treeDead = true;
    REQUIRE(Step(rig));
    CHECK(lookup.meshInfo.calls > readyCalls);
}

// lease 오류는 메시 에셋마다 Warning 한 번이고, 빈 lease(version null)로 보낸다. 같은 묶음이면 다시
// 보내지 않는다.
TEST(PlumeRender_MeshResourceLeaseWarning) {
    BatchLogs logs;
    LogInstallScope installed(logs.logs);
    MeshAssetLookup lookup;
    lookup.failLease = true;
    MeshRendererHost host;
    REQUIRE(host.Make());
    PlumeSceneRig rig;
    rig.source.options.positions = true;
    rig.source.options.spawnInfo = true;
    rig.source.AddUserInt("User.SpawnCount", MeshSpawnPerTick);
    rig.source.AddUserInt("User.SpawnGroup", 0);
    REQUIRE((rig.Begin() && rig.Prime()));
    rig.plumeScene->SetRenderAssetLookup(&lookup);
    REQUIRE(MakeMeshData(rig, host));
    const ObjectHandle component = rig.Spawn();
    REQUIRE(!component.IsNull());
    REQUIRE(rig.Load(component));
    REQUIRE(Step(rig));
    REQUIRE(Step(rig));
    REQUIRE(Step(rig));

    const EffectSceneProxy* proxy = rig.plumeScene->FindEffect(component);
    REQUIRE(proxy != nullptr);
    REQUIRE(proxy->sentMeshes.Size() == 3);
    CHECK(LeaselessKey(proxy->sentMeshes[0], RockAsset, 0));
    // Rock·Tree 에셋마다 한 번이다.
    CHECK(logs.Count(LeaseWarning) == 2);
}

} // namespace plume_mesh_resource_tests_file
