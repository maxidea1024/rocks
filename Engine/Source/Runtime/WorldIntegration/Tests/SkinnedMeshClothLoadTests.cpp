#include <AssetRuntime/Tests/AssetTestSupport.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>
#include <Mesh/SkeletalMesh/Clothing/ClothingData.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <PhysicsAssets/PhysicsAsset/PhysicsAsset.generated.h>
#include <PhysicsAssets/PhysicsAsset/PhysicsAsset.h>
#include <Platform/Fatal.h>
#include <TestSupport/Test.h>
#include <WorldIntegration/Components/SkinnedMeshShared.h>
#include <WorldIntegration/WorldIntegrationTypes.h>
#include "../Private/Components/SkinnedMeshClothRead.h"

// 로드 사본의 천 몫 시험이다(Docs/Design/ClothSimulation 13.3.14절·13.3.13절): 천 수·복사한
// 데이터·충돌 형상·LOD 천 번호, physics asset 없는 천은 충돌 없음, 천 없는 메시·렌더 몫 없는
// 사본은 빈 몫, 천 데이터 검증 위반·physics asset 검증 위반·Registry 없음은 Warning 뒤 빈 몫.
using namespace rocks;
namespace skinned_mesh_cloth_load_tests_file {

// 메시 패키지와 physics asset 패키지다(패키지마다 이름 없는 객체 하나).
constexpr uint64 ClothLoadPackageId = 0x7b1a;
constexpr uint64 ClothLoadPhysicsPackageId = 0x7b1b;
// 시험 메시 쿠킹 LOD 수와 천 격자 한 변 정점 수·간격(cm)이다.
constexpr usize ClothLoadMeshLods = 2;
constexpr uint32 ClothLoadSide = 2;
constexpr float ClothLoadSpacing = 10.0f;
// 메시 기준 pose 0번 본 scale X(UE RootBoneScale)와 천이 쓰는 본(arm)이다.
constexpr double ClothLoadRootScale = 2.0;
constexpr int32 ClothLoadArm = 1;
constexpr float ClothLoadSphereRadius = 3.0f;

// Manual 모드 로그에서 천 몫 Warning을 센다.
class ClothLoadWarnings final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.level == LogLevel::Warning &&
            event.category == "WorldIntegration.SkinnedMeshLoad" &&
            StringView(event.message)
                .Contains("clothing is not used", StringComparison::CaseSensitive)) {
            ++count;
        }

        return Result<void>::Success();
    }

    uint32 count = 0;
};

struct ClothLoadLogs {
    ClothLoadLogs() noexcept : logs(allocator, MakeConfig()) {
        {
            LogSystem reset(allocator, LogSystemConfig::ForTool());
            (void)reset.Start();
            LogInstallScope drained(reset);
        }

        if (!logs.Start() || !logs.AddSink(warnings)) {
            platform::Fatal("Manual log system did not start");
        }
    }

    static LogSystemConfig MakeConfig() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Debug;
        return config;
    }

    uint32 Pumped() noexcept {
        (void)logs.Pump();
        return warnings.count;
    }

    SystemAllocator allocator;
    ClothLoadWarnings warnings;
    LogSystem logs;
};

// side × side 격자 천 LOD 하나(정점마다 쓰는 본 0번)다.
void ClothLoadGrid(ClothingData& data, Allocator& allocator) noexcept {
    auto lod = data.lods.TryEmplaceBack(allocator);
    if (!lod) {
        return;
    }

    ClothSimMesh& mesh = lod.Value()->simMesh;
    for (uint32 y = 0; y < ClothLoadSide; ++y) {
        for (uint32 x = 0; x < ClothLoadSide; ++x) {
            (void)mesh.positions.TryPushBack(
                Vec3(x * ClothLoadSpacing, y * ClothLoadSpacing, 0.0f));
            (void)mesh.normals.TryPushBack(Vec3(0.0f, 0.0f, 1.0f));
            ClothVertexBones bones;
            bones.influenceCount = 1;
            bones.boneIndices[0] = 0;
            bones.boneWeights[0] = 1.0f;
            (void)mesh.boneData.TryPushBack(bones);
        }
    }

    const uint32 indices[] = {0, 1, 2, 1, 3, 2};
    (void)mesh.indices.TryAppend(Span<const uint32>(indices, 6));
    mesh.maxBoneWeights = 1;
    // 메시 LOD 0만 천 LOD 0을 쓴다.
    (void)data.lodMap.TryPushBack(0);
    (void)data.lodMap.TryPushBack(ClothNoLod);
    (void)data.usedBoneNames.TryPushBack(Name{});
    (void)data.usedBoneIndices.TryPushBack(ClothLoadArm);
    data.referenceBoneIndex = ClothLoadArm;
}

// 메시(본 root·arm, 쿠킹 LOD 둘 — LOD 0 천 섹션 둘: 천 1·천 0)와 다른 패키지의 physics asset이다.
struct ClothLoadRig {
    ClothLoadRig() noexcept {
        ready = env.Ready() && RegisterWorldIntegrationTypes(env.modules).IsOk();
        if (!ready) {
            return;
        }

        ObjectRegistry& registry = *env.source;
        auto package = NewPackage(registry, registry.OwnerAccess(),
                                  asset_test::FixedId(ClothLoadPackageId), PackageKind::Editor);
        auto physicsPackage =
            NewPackage(registry, registry.OwnerAccess(),
                       asset_test::FixedId(ClothLoadPhysicsPackageId), PackageKind::Editor);
        ready = package.IsOk() && physicsPackage.IsOk();
        if (!ready) {
            return;
        }

        mesh = asset_test::Make<SkeletalMesh>(registry, GeneratedType<SkeletalMesh>::Id(),
                                              package.Value().Handle(), "");
        physics = asset_test::Make<PhysicsAsset>(registry, GeneratedType<PhysicsAsset>::Id(),
                                                 physicsPackage.Value().Handle(), "");
        ready =
            !mesh.IsNull() && !physics.IsNull() &&
            asset_test::WithBorrow<SkeletalMesh>(registry, mesh, [&](SkeletalMesh& value) noexcept {
                const char* boneNames[] = {"root", "arm"};
                for (usize bone = 0; bone < 2; ++bone) {
                    BoneInfo info(env.allocator);
                    info.name = Intern(boneNames[bone]);
                    info.parentIndex = bone == 0 ? -1 : 0;
                    Transform pose = Transform::Identity();
                    if (bone == 0) {
                        pose.scale = Vec3d(ClothLoadRootScale, 1.0, 1.0);
                    }

                    if (!value.bones.bones.TryPushBack(Move(info)) ||
                        !value.bones.referencePose.TryPushBack(pose)) {
                        return false;
                    }
                }

                for (usize lod = 0; lod < ClothLoadMeshLods; ++lod) {
                    if (!value.renderData.lods.TryPushBack(SkinnedRenderLod(env.allocator))) {
                        return false;
                    }
                }

                const uint32 dataIndices[] = {1, 0};
                for (uint32 section = 0; section < 2; ++section) {
                    SkinnedClothSection cloth;
                    cloth.sectionIndex = section;
                    cloth.dataIndex = dataIndices[section];
                    if (!value.renderData.lods[0].clothSections.TryPushBack(cloth)) {
                        return false;
                    }
                }

                return true;
            });
    }

    Name Intern(StringView text) noexcept {
        return env.names.TryIntern(text).Value();
    }

    // 천 둘(Cape — physics asset 있음, Skirt — 없음)을 더한다.
    bool AddCloths() noexcept {
        ObjectRegistry& registry = *env.source;
        return asset_test::WithBorrow<SkeletalMesh>(
            registry, mesh, [&](SkeletalMesh& value) noexcept {
                for (usize index = 0; index < 2; ++index) {
                    auto added = registry.AddElement(registry.OwnerAccess(), mesh, value.clothing);
                    if (!added) {
                        return false;
                    }

                    ClothingData& data = value.clothing[added.Value()];
                    ClothLoadGrid(data, env.allocator);
                    data.name = Intern(index == 0 ? StringView("Cape") : StringView("Skirt"));
                }

                return registry
                    .SetElementReference(registry.OwnerAccess(), mesh, value.clothing, 0,
                                         value.clothing[0].physicsAsset, physics)
                    .IsOk();
            });
    }

    // physics asset body를 더한다(arm 구 — duplicate면 arm body를 하나 더 — 검증 위반).
    bool AddBodies(bool duplicate) noexcept {
        ObjectRegistry& registry = *env.source;
        return asset_test::WithBorrow<PhysicsAsset>(
            registry, physics, [&](PhysicsAsset& value) noexcept {
                for (int body = 0; body < (duplicate ? 2 : 1); ++body) {
                    auto added = registry.AddElement(registry.OwnerAccess(), physics, value.bodies);
                    if (!added) {
                        return false;
                    }

                    PhysicsAssetBody& item = value.bodies[added.Value()];
                    item.boneName = Intern("arm");
                    CollisionSphere sphere;
                    sphere.radius = ClothLoadSphereRadius;
                    if (!item.geometry.spheres.TryPushBack(sphere)) {
                        return false;
                    }
                }

                return true;
            });
    }

    // 렌더 몫(LOD 수만 — 천 몫은 lods 수만 본다)을 갖춘 사본에 천 몫을 읽는다.
    bool Read(SkinnedMeshShared& out, bool withRegistry = true, bool withLods = true) noexcept {
        for (usize lod = 0; withLods && lod < ClothLoadMeshLods; ++lod) {
            if (!out.lods.TryPushBack(SkinnedMeshLodInfo(env.allocator))) {
                return false;
            }
        }

        const SkeletalMesh* value = asset_test::Pointer<SkeletalMesh>(*env.source, mesh);
        return value != nullptr &&
               ReadSkinnedMeshCloth(*value, withRegistry ? env.source.Get() : nullptr, out).IsOk();
    }

    asset_test::AssetEnv env;
    ObjectHandle mesh;
    ObjectHandle physics;
    bool ready = false;
};

bool ClothLoadEmpty(const SkinnedMeshShared& shared) noexcept {
    for (const SkinnedMeshLodInfo& lod : shared.lods) {
        if (!lod.clothDataIndices.IsEmpty()) {
            return false;
        }
    }

    return shared.cloth.IsEmpty();
}

// 천 둘: 데이터 복사(physicsAsset null), Cape 충돌(구 하나·arm·root scale), Skirt 충돌 없음, LOD 0
// 천 번호 {1, 0}, LOD 1 없음.
TEST(SkinnedMeshClothLoad_ReadsClothPart) {
    ClothLoadLogs logs;
    LogInstallScope installed(logs.logs);
    ClothLoadRig rig;
    REQUIRE(rig.ready && rig.AddBodies(false) && rig.AddCloths());
    SkinnedMeshShared shared(rig.env.allocator);
    REQUIRE(rig.Read(shared));
    CHECK(logs.Pumped() == 0);
    REQUIRE(shared.cloth.Size() == 2);
    const SkinnedMeshLodInfo& lod0 = shared.lods[0];
    REQUIRE(lod0.clothDataIndices.Size() == 2);
    CHECK(lod0.clothDataIndices[0] == 1 && lod0.clothDataIndices[1] == 0);
    CHECK(shared.lods[1].clothDataIndices.IsEmpty());
    const SkinnedMeshCloth& cape = shared.cloth[0];
    REQUIRE(cape.data);
    CHECK(cape.data->name == rig.Intern("Cape"));
    CHECK(cape.data->physicsAsset.Handle().IsNull());
    REQUIRE(cape.data->lods.Size() == 1);
    CHECK(cape.data->lods[0].simMesh.positions.Size() == ClothLoadSide * ClothLoadSide);
    CHECK(cape.data->lods[0].simMesh.positions[3] ==
          Vec3(ClothLoadSpacing, ClothLoadSpacing, 0.0f));
    CHECK(cape.data->referenceBoneIndex == ClothLoadArm);
    CHECK(cape.hasCollision);
    REQUIRE(cape.collision.spheres.Size() == 1);
    // 구는 body 0번에 붙고 body 0번은 arm 뼈다.
    CHECK(cape.collision.spheres[0].bone == 0);
    REQUIRE(cape.collision.usedBones.Size() == 1);
    CHECK(cape.collision.usedBones[0] == ClothLoadArm);
    CHECK(cape.collision.spheres[0].radius == ClothLoadSphereRadius);
    CHECK(cape.collision.rootBoneScale == ClothLoadRootScale);
    const SkinnedMeshCloth& skirt = shared.cloth[1];
    REQUIRE(skirt.data);
    CHECK(skirt.data->name == rig.Intern("Skirt"));
    CHECK(!skirt.hasCollision);
    CHECK(skirt.collision.spheres.IsEmpty() && skirt.collision.usedBones.IsEmpty());
}

// 천 없는 메시는 빈 몫(천 섹션도 없다 — 렌더 검증), 렌더 몫이 없으면 천이 있어도 빈 몫이다.
TEST(SkinnedMeshClothLoad_EmptyParts) {
    ClothLoadLogs logs;
    LogInstallScope installed(logs.logs);
    ClothLoadRig rig;
    REQUIRE(rig.ready && rig.AddBodies(false));
    REQUIRE(asset_test::WithBorrow<SkeletalMesh>(*rig.env.source, rig.mesh,
                                                 [](SkeletalMesh& value) noexcept {
                                                     value.renderData.lods[0].clothSections.Clear();
                                                     return true;
                                                 }));
    SkinnedMeshShared none(rig.env.allocator);
    REQUIRE(rig.Read(none));
    CHECK(none.lods.Size() == ClothLoadMeshLods && ClothLoadEmpty(none));
    REQUIRE(rig.AddCloths());
    SkinnedMeshShared noRender(rig.env.allocator);
    REQUIRE(rig.Read(noRender, true, false));
    CHECK(noRender.lods.IsEmpty() && noRender.cloth.IsEmpty());
    CHECK(logs.Pumped() == 0);
}

// CXD35: physics asset 검증 위반(같은 뼈 body 둘), Registry 없음, 천 데이터 검증 위반(이름 같음)은
// Warning 하나 뒤 천 몫 전체(cloth·LOD 천 번호)가 빈다.
TEST(SkinnedMeshClothLoad_UnusableClothingWarns) {
    ClothLoadLogs logs;
    LogInstallScope installed(logs.logs);
    {
        ClothLoadRig rig;
        REQUIRE(rig.ready && rig.AddBodies(true) && rig.AddCloths());
        SkinnedMeshShared shared(rig.env.allocator);
        REQUIRE(rig.Read(shared));
        CHECK(shared.lods.Size() == ClothLoadMeshLods && ClothLoadEmpty(shared));
        CHECK(logs.Pumped() == 1);
    }

    {
        ClothLoadRig rig;
        REQUIRE(rig.ready && rig.AddBodies(false) && rig.AddCloths());
        SkinnedMeshShared shared(rig.env.allocator);
        REQUIRE(rig.Read(shared, false));
        CHECK(ClothLoadEmpty(shared));
        CHECK(logs.Pumped() == 2);
    }

    ClothLoadRig rig;
    REQUIRE(rig.ready && rig.AddBodies(false) && rig.AddCloths());
    REQUIRE(asset_test::WithBorrow<SkeletalMesh>(*rig.env.source, rig.mesh,
                                                 [&](SkeletalMesh& value) noexcept {
                                                     value.clothing[1].name = rig.Intern("Cape");
                                                     return true;
                                                 }));
    SkinnedMeshShared shared(rig.env.allocator);
    REQUIRE(rig.Read(shared));
    CHECK(ClothLoadEmpty(shared));
    CHECK(logs.Pumped() == 3);
}

} // namespace skinned_mesh_cloth_load_tests_file
