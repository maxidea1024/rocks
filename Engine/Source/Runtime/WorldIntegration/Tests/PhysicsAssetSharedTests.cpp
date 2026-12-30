#include <AssetRuntime/Tests/AssetTestSupport.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <PhysicsAssets/PhysicalMaterial.generated.h>
#include <PhysicsAssets/PhysicalMaterial.h>
#include <PhysicsAssets/PhysicsAsset/PhysicsAsset.generated.h>
#include <PhysicsAssets/PhysicsAsset/PhysicsAsset.h>
#include <Platform/Fatal.h>
#include <TestSupport/Test.h>
#include <World/Physics/ConvexHullPoints.h>
#include <WorldIntegration/Physics/PhysicsAssetShared.h>

// physics asset 로드 사본 시험이다(Docs/Design/PhysicsModule 9.3절 PH9b2): 쿠킹 패키지에서 읽은
// 에셋을 사본으로 옮긴다 — 형상 원소(정적 메시와 같은 변환·convex 점), BodySettings·프로필 깊은
// 복사, 물리 재질 해석, constraint·쌍·이름 표. 검증 위반 에셋은 CorruptData와 Warning, 쓸 수 없는
// 물리 재질은 그 body만 기본 재질과 Warning, 다른 클래스는 TypeMismatch.
using namespace rocks;
namespace physics_asset_shared_tests_file {

constexpr uint64 AssetPackageId = 0x9c00;
constexpr uint64 MaterialPackageId = 0x9c01;
constexpr float MaterialFriction = 0.25f;
// 범위 밖 반발(쓸 수 없는 재질 — [0, 1] 밖)이다.
constexpr float BadRestitution = 2.0f;
constexpr float CapsuleRadius = 10.0f;
constexpr float CapsuleLength = 20.0f;
const Vec3d CapsuleCenter(0.0, 0.0, 5.0);
constexpr float BodyLinearDamping = 0.5f;
constexpr float ProfileStrength = 1000.0f;
constexpr double SlerpStiffness = 250.0;

// Manual 모드 로그에서 PhysicsAssetLoad Warning을 센다.
class LoadWarnings final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.level == LogLevel::Warning &&
            event.category == "WorldIntegration.PhysicsAssetLoad") {
            ++count;
            if (StringView(event.message)
                    .Contains("PhysMaterialUnresolved", StringComparison::CaseSensitive)) {
                ++materials;
            }
        }

        return Result<void>::Success();
    }

    uint32 count = 0;
    uint32 materials = 0;
};

struct Logs {
    Logs() noexcept : logs(allocator, MakeConfig()) {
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

    LoadWarnings& Pumped() noexcept {
        (void)logs.Pump();
        return warnings;
    }

    SystemAllocator allocator;
    LoadWarnings warnings;
    LogSystem logs;
};

// 쿠킹 패키지 둘(재질·physics asset)을 쓰고 target Registry에 올린다.
struct SharedRig {
    SharedRig() noexcept {
        ready = env.Ready();
    }

    Name Intern(StringView text) noexcept {
        return env.names.TryIntern(text).Value();
    }

    // 재질 패키지를 만든다(restitution은 friction 재질 또는 범위 밖 값).
    bool MakeMaterial(bool usable) noexcept {
        ObjectRegistry& registry = *env.source;
        auto made = NewPackage(registry, registry.OwnerAccess(),
                               asset_test::FixedId(MaterialPackageId), PackageKind::Cooked);
        if (!made) {
            return false;
        }

        materialPackage = made.Value().Handle();
        material = asset_test::Make<PhysicalMaterial>(
            registry, GeneratedType<PhysicalMaterial>::Id(), materialPackage, "");
        return !material.IsNull() && asset_test::WithBorrow<PhysicalMaterial>(
                                         registry, material, [&](PhysicalMaterial& value) noexcept {
                                             value.friction = MaterialFriction;
                                             value.restitution =
                                                 usable ? value.restitution : BadRestitution;
                                             return true;
                                         });
    }

    // body 셋(pelvis 캡슐·재질, spine convex, head 형상 없음), constraint 둘, 쌍 하나다.
    bool MakeAsset(bool duplicateBone = false) noexcept {
        ObjectRegistry& registry = *env.source;
        auto made = NewPackage(registry, registry.OwnerAccess(),
                               asset_test::FixedId(AssetPackageId), PackageKind::Cooked);
        if (!made) {
            return false;
        }

        assetPackage = made.Value().Handle();
        const ObjectHandle handle = asset_test::Make<PhysicsAsset>(
            registry, GeneratedType<PhysicsAsset>::Id(), assetPackage, "");
        if (handle.IsNull()) {
            return false;
        }

        const StringView bones[] = {"pelvis", "spine", duplicateBone ? "pelvis" : "head"};
        return asset_test::WithBorrow<PhysicsAsset>(
            registry, handle, [&](PhysicsAsset& asset) noexcept {
                for (StringView bone : bones) {
                    auto added = registry.AddElement(registry.OwnerAccess(), handle, asset.bodies);
                    if (!added) {
                        return false;
                    }

                    asset.bodies[added.Value()].boneName = Intern(bone);
                }

                PhysicsAssetBody& pelvis = asset.bodies[0];
                CollisionCapsule capsule;
                capsule.radius = CapsuleRadius;
                capsule.length = CapsuleLength;
                capsule.center = CapsuleCenter;
                capsule.collisionEnabled = CollisionEnabled::QueryOnly;
                pelvis.physicsType = BodyPhysicsType::Kinematic;
                pelvis.settings.linearDamping = BodyLinearDamping;
                PhysicalAnimationProfile profile;
                profile.profileName = Intern("Ragdoll");
                profile.data.orientationStrength = ProfileStrength;
                if (!pelvis.geometry.capsules.TryPushBack(capsule) ||
                    !pelvis.physicalAnimationProfiles.TryPushBack(profile) ||
                    !registry.SetElementReference(registry.OwnerAccess(), handle, asset.bodies, 0,
                                                  pelvis.physicalMaterial, material)) {
                    return false;
                }

                ConvexGeometry hull(env.allocator);
                const Vec3d corners[] = {Vec3d(0.0, 0.0, 0.0), Vec3d(10.0, 0.0, 0.0),
                                         Vec3d(0.0, 10.0, 0.0), Vec3d(0.0, 0.0, 10.0)};
                CollisionConvex convex;
                if (!hull.vertices.TryAppend(Span<const Vec3d>(corners, 4)) ||
                    !StoreConvexGeometry(hull, bulk, convex) ||
                    !asset.bodies[1].geometry.convexes.TryPushBack(convex)) {
                    return false;
                }

                asset.bodies[2].considerForBounds = false;
                const StringView joints[][2] = {{"spine", "pelvis"}, {"head", "spine"}};
                for (const auto& joint : joints) {
                    PhysicsAssetConstraint constraint(env.allocator);
                    constraint.jointName = Intern(joint[0]);
                    constraint.childBone = Intern(joint[0]);
                    constraint.parentBone = Intern(joint[1]);
                    constraint.defaults.drives.slerp.stiffness = SlerpStiffness;
                    if (!asset.constraints.TryPushBack(Move(constraint))) {
                        return false;
                    }
                }

                ConstraintProfile loose;
                loose.profileName = Intern("Loose");
                PhysicsAssetBodyPair first;
                first.first = 0;
                first.second = 2;
                PhysicsAssetBodyPair second;
                second.first = 1;
                second.second = 2;
                asset.notForDedicatedServer = true;
                return asset.constraints[1].profiles.TryPushBack(loose).IsOk() &&
                       asset.collisionDisabledPairs.TryPushBack(first).IsOk() &&
                       asset.collisionDisabledPairs.TryPushBack(second).IsOk();
            });
    }

    // 두 패키지를 쓰고 재질 → physics asset 순으로 target에 올린다. loaded는 physics asset이다.
    bool Load() noexcept {
        ObjectRegistry& registry = *env.source;
        PackageWriteOptions options = asset_test::CookedOptions();
        Array<uint8> materialBytes =
            asset_test::Write(env.allocator, registry, materialPackage, options);
        options.bulkSource = &bulk;
        Array<uint8> assetBytes = asset_test::Write(env.allocator, registry, assetPackage, options);
        if (materialBytes.IsEmpty() || assetBytes.IsEmpty()) {
            return false;
        }

        Array<uint8> materialFiles[1] = {Move(materialBytes)};
        ObjectHandle materialHandles[1];
        if (!asset_test::LoadAll(env, *env.target, materialFiles, PackageKind::Cooked, nullptr,
                                 materialRoots, materialHandles)) {
            return false;
        }

        resolver.Add(asset_test::FixedId(MaterialPackageId), materialHandles[0]);
        Array<uint8> assetFiles[1] = {Move(assetBytes)};
        ObjectHandle assetHandles[1];
        if (!asset_test::LoadAll(env, *env.target, assetFiles, PackageKind::Cooked, &resolver,
                                 assetRoots, assetHandles)) {
            return false;
        }

        ObjectRegistry& target = *env.target;
        auto found = target.FindObject(target.OwnerAccess(), assetHandles[0], StringView());
        auto foundMaterial =
            target.FindObject(target.OwnerAccess(), materialHandles[0], StringView());
        if (!found || !foundMaterial) {
            return false;
        }

        loaded = found.Value();
        loadedMaterial = foundMaterial.Value();
        return true;
    }

    Result<void> Read(PhysicsAssetShared& out) noexcept {
        ObjectRegistry& target = *env.target;
        return ReadPhysicsAssetShared(target, target.OwnerAccess(), loaded, out);
    }

    asset_test::AssetEnv env;
    bool ready = false;
    MemoryBulkSource bulk{env.allocator};
    asset_test::TestResolver resolver;
    ObjectHandle materialPackage;
    ObjectHandle material;
    ObjectHandle assetPackage;
    RootRef<Object> materialRoots[1];
    RootRef<Object> assetRoots[1];
    ObjectHandle loaded;
    ObjectHandle loadedMaterial;
};

// body마다 천 환경 몫이다(Docs/Design/ClothSimulation 13.4.9절 — CXD45): 원소 값 사본(뼈 공간
// 캡슐), convex 캐시(package bulk의 점 — 모든 구성에서 present, 사면체 면 넷), 형상 없는 body는 빈
// 사본, 삼각형 메시는 늘 0이다.
TEST(PhysicsAssetShared_ClothEnvironmentPerBody) {
    constexpr usize TetrahedronFaceCount = 4;
    SharedRig rig;
    REQUIRE(rig.ready && rig.MakeMaterial(true) && rig.MakeAsset() && rig.Load());
    PhysicsAssetShared shared(rig.env.allocator);
    REQUIRE(rig.Read(shared));
    REQUIRE(shared.bodies.Size() == 3);
    const ClothEnvironmentGeometry& pelvis = shared.bodies[0].clothEnvironment;
    REQUIRE(pelvis.geometry.capsules.Size() == 1);
    CHECK(pelvis.geometry.ElementCount() == 1);
    CHECK(pelvis.geometry.capsules[0].radius == CapsuleRadius);
    CHECK(pelvis.geometry.capsules[0].length == CapsuleLength);
    CHECK(pelvis.geometry.capsules[0].center.Equals(CapsuleCenter, 0.0));
    CHECK(pelvis.convexes.IsEmpty() && pelvis.triangleMeshCount == 0);
    const ClothEnvironmentGeometry& spine = shared.bodies[1].clothEnvironment;
    REQUIRE(spine.geometry.convexes.Size() == 1);
    CHECK(spine.geometry.ElementCount() == 1);
    REQUIRE(spine.convexes.Size() == 1);
    CHECK(spine.convexes[0].present && spine.convexes[0].faces.Size() == TetrahedronFaceCount);
    CHECK(spine.triangleMeshCount == 0);
    const ClothEnvironmentGeometry& head = shared.bodies[2].clothEnvironment;
    CHECK(head.geometry.ElementCount() == 0 && head.convexes.IsEmpty() &&
          head.triangleMeshCount == 0);
}

// 읽은 사본: body 값·형상(캡슐 반높이 = length/2 + 반경, 중심·질의 전용 플래그, convex 점 넷 —
// Release는 미룸), BodySettings·프로필 복사, 재질(원천 = 재질 에셋 id·마찰), 형상 없는 body는 원소
// 0, constraint 값·프로필, 쌍·이름 표, 에셋 id·notForDedicatedServer. Warning 없음.
TEST(PhysicsAssetShared_ReadCopiesValues) {
    Logs logs;
    LogInstallScope installed(logs.logs);
    SharedRig rig;
    REQUIRE(rig.ready && rig.MakeMaterial(true) && rig.MakeAsset() && rig.Load());
    PhysicsAssetShared shared(rig.env.allocator);
    REQUIRE(rig.Read(shared));
    CHECK(shared.asset == asset_test::FixedId(AssetPackageId));
    CHECK(shared.notForDedicatedServer);
    REQUIRE(shared.bodies.Size() == 3);
    const PhysicsAssetBodyShared& pelvis = shared.bodies[0];
    CHECK(pelvis.boneName == rig.Intern("pelvis"));
    CHECK(pelvis.physicsType == BodyPhysicsType::Kinematic);
    REQUIRE(pelvis.elements.Size() == 1);
    CHECK(pelvis.elements[0].kind == BodyGeometryKind::Capsule);
    CHECK(pelvis.elements[0].radius == CapsuleRadius);
    CHECK(pelvis.elements[0].halfHeight == CapsuleLength * 0.5 + CapsuleRadius);
    CHECK(pelvis.elements[0].center.Equals(CapsuleCenter, 0.0));
    CHECK(pelvis.elements[0].collisionEnabled == CollisionEnabled::QueryOnly);
    CHECK(pelvis.settings.linearDamping == BodyLinearDamping);
    REQUIRE(pelvis.physicalAnimationProfiles.Size() == 1);
    CHECK(pelvis.physicalAnimationProfiles[0].profileName == rig.Intern("Ragdoll") &&
          pelvis.physicalAnimationProfiles[0].data.orientationStrength == ProfileStrength);
    CHECK(pelvis.material.source == asset_test::FixedId(MaterialPackageId));
    CHECK(pelvis.material.friction == MaterialFriction);
    const PhysicsAssetBodyShared& spine = shared.bodies[1];
    CHECK(spine.material.source.IsNull());
    if constexpr (ROCKS_BUILD_RELEASE) {
        CHECK(spine.elements.IsEmpty() && spine.deferredConvexes == 1);
    } else {
        REQUIRE(spine.elements.Size() == 1);
        CHECK(spine.elements[0].kind == BodyGeometryKind::Convex);
        CHECK(spine.elements[0].convex && spine.elements[0].convex->points.Size() == 4);
        CHECK(spine.deferredConvexes == 0);
    }

    CHECK(shared.bodies[2].elements.IsEmpty() && !shared.bodies[2].considerForBounds);
    REQUIRE(shared.constraints.Size() == 2);
    CHECK(shared.constraints[0].childBone == rig.Intern("spine") &&
          shared.constraints[0].parentBone == rig.Intern("pelvis"));
    CHECK(shared.constraints[1].defaults.drives.slerp.stiffness == SlerpStiffness);
    REQUIRE(shared.constraints[1].profiles.Size() == 1);
    CHECK(shared.constraints[1].profiles[0].profileName == rig.Intern("Loose"));
    CHECK(shared.FindBodyIndex(rig.Intern("head")) == 2);
    CHECK(shared.FindBodyIndex(rig.Intern("tail")) == -1);
    // 이름 표는 대소문자를 가리지 않는다(Name 비교).
    CHECK(shared.FindBodyIndex(rig.Intern("PELVIS")) == 0);
    CHECK(shared.FindConstraintIndex(rig.Intern("head")) == 1);
    CHECK(shared.FindConstraintIndex(rig.Intern("pelvis")) == -1);
    // 정렬 표의 앞·끝 쌍(이분 탐색 양쪽 갈래), 없는 쌍, 같은 번호, 범위 밖 번호(UE — 표에 없으면
    // 참).
    REQUIRE(shared.collisionDisabledPairs.Size() == 2);
    CHECK(!shared.IsCollisionEnabled(0, 2) && !shared.IsCollisionEnabled(2, 0));
    CHECK(!shared.IsCollisionEnabled(1, 2) && !shared.IsCollisionEnabled(2, 1));
    CHECK(shared.IsCollisionEnabled(0, 1) && !shared.IsCollisionEnabled(1, 1));
    CHECK(shared.IsCollisionEnabled(-1, 0) && shared.IsCollisionEnabled(0, 3));
    // 천 충돌 원천 몸(ClothSimulation 13.4.4절): 모든 body 이름, pelvis 캡슐의 구 둘·연결 하나
    // (구 bone = body 번호). convex는 꺼내지 않는다.
    REQUIRE(shared.clothCollisionSource.boneNames.Size() == 3);
    CHECK(shared.clothCollisionSource.boneNames[1] == rig.Intern("spine"));
    REQUIRE(shared.clothCollisionSource.shapes.spheres.Size() == 2);
    CHECK(shared.clothCollisionSource.shapes.spheres[0].bone == 0 &&
          shared.clothCollisionSource.shapes.spheres[1].bone == 0);
    CHECK(shared.clothCollisionSource.shapes.spheres[0].radius == CapsuleRadius);
    REQUIRE(shared.clothCollisionSource.shapes.connections.Size() == 1);
    CHECK(logs.Pumped().count == 0);
}

// 쓸 수 없는 물리 재질(범위 밖 반발)은 그 body만 기본 재질이고 Warning(PhysMaterialUnresolved)
// 하나다 — 읽기는 성공한다.
TEST(PhysicsAssetShared_UnusableMaterialWarns) {
    Logs logs;
    LogInstallScope installed(logs.logs);
    SharedRig rig;
    REQUIRE(rig.ready && rig.MakeMaterial(false) && rig.MakeAsset() && rig.Load());
    PhysicsAssetShared shared(rig.env.allocator);
    REQUIRE(rig.Read(shared));
    REQUIRE(shared.bodies.Size() == 3);
    CHECK(shared.bodies[0].material.source.IsNull());
    const LoadWarnings& warnings = logs.Pumped();
    CHECK(warnings.count == 1 && warnings.materials == 1);
}

// 검증 위반(같은 뼈 이름) 에셋은 CorruptData와 Warning 하나다. 다른 클래스 객체는 TypeMismatch다.
TEST(PhysicsAssetShared_RejectsInvalidAssetAndOtherClass) {
    Logs logs;
    LogInstallScope installed(logs.logs);
    SharedRig rig;
    REQUIRE(rig.ready && rig.MakeMaterial(true) && rig.MakeAsset(true) && rig.Load());
    PhysicsAssetShared shared(rig.env.allocator);
    auto read = rig.Read(shared);
    CHECK(!read && read.Error() == ErrorCode::CorruptData);
    CHECK(logs.Pumped().count == 1);
    PhysicsAssetShared other(rig.env.allocator);
    ObjectRegistry& target = *rig.env.target;
    auto wrong = ReadPhysicsAssetShared(target, target.OwnerAccess(), rig.loadedMaterial, other);
    CHECK(!wrong && wrong.Error() == ErrorCode::TypeMismatch);
}

// 비어 있지 않은 out은 InvalidArgument다(번호 표가 어긋나지 않게 — 받은 값은 그대로).
TEST(PhysicsAssetShared_RejectsNonEmptyOutput) {
    Logs logs;
    LogInstallScope installed(logs.logs);
    SharedRig rig;
    REQUIRE(rig.ready && rig.MakeMaterial(true) && rig.MakeAsset() && rig.Load());
    PhysicsAssetShared shared(rig.env.allocator);
    REQUIRE(rig.Read(shared));
    auto again = rig.Read(shared);
    CHECK(!again && again.Error() == ErrorCode::InvalidArgument);
    CHECK(shared.bodies.Size() == 3 && shared.constraints.Size() == 2);
    CHECK(logs.Pumped().count == 0);
}

} // namespace physics_asset_shared_tests_file
