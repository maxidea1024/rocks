#include <AssetRuntime/Tests/AssetTestSupport.h>
#include <Base/Endian.h>
#include <Collision/ConstraintValidation.h>
#include <PhysicsAssets/PhysicalMaterial.generated.h>
#include <PhysicsAssets/PhysicalMaterial.h>
#include <PhysicsAssets/PhysicsAsset/PhysicsAsset.generated.h>
#include <PhysicsAssets/PhysicsAsset/PhysicsAsset.h>
#include <PhysicsAssets/PhysicsAsset/PhysicsAssetValidation.h>
#include <Platform/Memory.h>
#include <TestSupport/Test.h>
#include <stdio.h>

// physics asset 시험이다(Docs/Design/PhysicsModule 9.3절 PH9b): UE 기본값, 찾기·충돌 표, 검증
// 규칙마다 양성·음성, 패키지 왕복(에디터·쿠킹 — body 형상·볼록 bulk·물리 재질 참조·프로필),
// constraint 값 검증 경계, 진단 이름.
using namespace rocks;
namespace physics_asset_tests_file {

inline TypeId PhysicsAssetType() noexcept {
    return GeneratedType<PhysicsAsset>::Id();
}

// 왕복 시험의 물리 재질 패키지 id다.
constexpr uint64 MaterialPackageId = 0x9b5f;

inline TypeId PhysicalMaterialType() noexcept {
    return GeneratedType<PhysicalMaterial>::Id();
}

double NaN() noexcept {
    return platform::BitCast<double>(0x7ff8000000000000ull);
}

float FloatNaN() noexcept {
    return platform::BitCast<float>(0x7fc00000u);
}

// 시험 패키지 하나와 그 안의 physics asset이다.
struct AssetRig {
    explicit AssetRig(uint64 id, PackageKind kind = PackageKind::Editor) noexcept {
        if (!env.Ready()) {
            return;
        }

        ObjectRegistry& registry = *env.source;
        auto made = NewPackage(registry, registry.OwnerAccess(), asset_test::FixedId(id), kind);
        if (!made) {
            return;
        }

        package = made.Value().Handle();
        handle = asset_test::Make<PhysicsAsset>(registry, PhysicsAssetType(), package, "");
        asset = asset_test::Pointer<PhysicsAsset>(registry, handle);
    }

    bool Ready() const noexcept {
        return asset != nullptr;
    }

    Name Intern(StringView text) noexcept {
        return env.names.TryIntern(text).Value();
    }

    // 기본 body를 더하고 번호를 돌려준다(실패면 -1).
    int32 AddBody(StringView bone) noexcept {
        ObjectRegistry& registry = *env.source;
        int32 index = -1;
        const Name name = Intern(bone);
        (void)asset_test::WithBorrow<PhysicsAsset>(
            registry, handle, [&](PhysicsAsset& value) noexcept {
                auto added = registry.AddElement(registry.OwnerAccess(), handle, value.bodies);
                if (!added) {
                    return false;
                }

                value.bodies[added.Value()].boneName = name;
                index = static_cast<int32>(added.Value());
                return true;
            });
        return index;
    }

    // child·parent 뼈를 잇는 constraint를 더한다(jointName = child).
    bool AddConstraint(StringView child, StringView parent) noexcept {
        PhysicsAssetConstraint constraint(env.allocator);
        constraint.jointName = Intern(child);
        constraint.childBone = Intern(child);
        constraint.parentBone = Intern(parent);
        return asset->constraints.TryPushBack(Move(constraint)).IsOk();
    }

    Result<void> Validate(PhysicsAssetDiagnostic* failure = nullptr) noexcept {
        Package* value = asset_test::Pointer<Package>(*env.source, package);
        if (value == nullptr) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        return ValidatePhysicsAsset(*asset, *value, env.allocator, failure);
    }

    asset_test::AssetEnv env;
    ObjectHandle package;
    ObjectHandle handle;
    PhysicsAsset* asset = nullptr;
};

// 정상 기준 에셋이다: pelvis(캡슐·프로필), spine(구), head(형상 없음 — 정상), constraint 둘(head에
// 프로필), 쌍 (0, 2).
bool FillBaseline(AssetRig& rig) noexcept {
    if (rig.AddBody("pelvis") != 0 || rig.AddBody("spine") != 1 || rig.AddBody("head") != 2) {
        return false;
    }

    PhysicsAsset& asset = *rig.asset;
    CollisionCapsule capsule;
    capsule.radius = 10.0f;
    capsule.length = 20.0f;
    CollisionSphere sphere;
    sphere.radius = 8.0f;
    PhysicalAnimationProfile profile;
    profile.profileName = rig.Intern("Ragdoll");
    profile.data.orientationStrength = 1000.0f;
    if (!asset.bodies[0].geometry.capsules.TryPushBack(capsule) ||
        !asset.bodies[1].geometry.spheres.TryPushBack(sphere) ||
        !asset.bodies[0].physicalAnimationProfiles.TryPushBack(profile)) {
        return false;
    }

    if (!rig.AddConstraint("spine", "pelvis") || !rig.AddConstraint("head", "spine")) {
        return false;
    }

    ConstraintProfile loose;
    loose.profileName = rig.Intern("Loose");
    loose.values.limits.swing1 = ConstraintMotion::Free;
    if (!asset.constraints[1].profiles.TryPushBack(loose)) {
        return false;
    }

    PhysicsAssetBodyPair pair;
    pair.first = 0;
    pair.second = 2;
    return asset.collisionDisabledPairs.TryPushBack(pair).IsOk();
}

// 기준 에셋을 mutate로 바꿔 검증하고 진단이 기대와 같은지 본다.
template <class Mutate>
bool ExpectIssue(uint64 id, Mutate&& mutate, PhysicsAssetIssue issue, uint32 index,
                 uint32 related = PhysicsAssetNoIndex) noexcept {
    AssetRig rig(id);
    if (!rig.Ready() || !FillBaseline(rig) || !rig.Validate()) {
        return false;
    }

    if (!mutate(rig)) {
        return false;
    }

    PhysicsAssetDiagnostic failure;
    auto valid = rig.Validate(&failure);
    const bool matched = !valid && valid.Error() == ErrorCode::CorruptData &&
                         failure.error == ErrorCode::CorruptData && failure.issue == issue &&
                         failure.index == index && failure.related == related;
    if (!matched) {
        printf("issue %s index %u related %u (expected %s %u %u)\n",
               PhysicsAssetIssueName(failure.issue), failure.index, failure.related,
               PhysicsAssetIssueName(issue), index, related);
    }

    return matched;
}

// UE 기본값: USkeletalBodySetup(PhysicsType Default·응답 Enabled·bConsiderForBounds 참·
// bSkipScaleFromAnimation 거짓), FPhysicalAnimationData 생성자(로컬 참·세기·힘 0), constraint
// 프로필 값은 Collision 기본(UE FConstraintProfileProperties), 쌍 0·0, 에셋 notForDedicatedServer
// 거짓.
TEST(PhysicsAsset_Defaults) {
    SystemAllocator allocator;
    PhysicsAssetBody body(allocator);
    CHECK(body.boneName.IsNone());
    CHECK(body.physicsType == BodyPhysicsType::Default);
    CHECK(body.collisionResponse == BodyCollisionResponse::Enabled);
    CHECK(body.considerForBounds && !body.skipScaleFromAnimation);
    CHECK(body.geometry.spheres.IsEmpty() && body.physicalAnimationProfiles.IsEmpty());
    CHECK(body.physicalMaterial.Handle().IsNull());
    CHECK(body.settings.collisionEnabled == CollisionEnabled::QueryAndPhysics);
    PhysicalAnimationData data;
    CHECK(data.isLocalSimulation && data.orientationStrength == 0.0f &&
          data.angularVelocityStrength == 0.0f && data.positionStrength == 0.0f &&
          data.velocityStrength == 0.0f && data.maxLinearForce == 0.0f &&
          data.maxAngularForce == 0.0f && data.bodyName.IsNone());
    ConstraintProfileValues values;
    CHECK(!values.disableCollision);
    CHECK(values.limits.linearX == ConstraintMotion::Locked &&
          values.limits.swing1 == ConstraintMotion::Free);
    CHECK(values.breaking.linearThreshold == DefaultConstraintLinearBreakThreshold);
    PhysicsAssetConstraint constraint(allocator);
    CHECK(constraint.jointName.IsNone() && constraint.profiles.IsEmpty());
    CHECK(constraint.childFrame.scale.Equals(Vec3d::One(), 0.0));
    PhysicsAssetBodyPair pair;
    CHECK(pair.first == 0 && pair.second == 0);
    AssetRig rig(0x9b00);
    REQUIRE(rig.Ready());
    CHECK(!rig.asset->notForDedicatedServer && rig.asset->bodies.Size() == 0);
}

// 찾기(UE FindBodyIndex·FindConstraintIndex — 없으면 -1)와 충돌 표(UE IsCollisionEnabled — 같은
// 번호 거짓, 쌍 순서 무관, 범위 밖 번호는 쌍이 없으니 참 — UE와 같다).
TEST(PhysicsAsset_FindAndCollisionTable) {
    AssetRig rig(0x9b01);
    REQUIRE(rig.Ready() && FillBaseline(rig));
    const PhysicsAsset& asset = *rig.asset;
    CHECK(asset.FindBodyIndex(rig.Intern("pelvis")) == 0);
    CHECK(asset.FindBodyIndex(rig.Intern("head")) == 2);
    CHECK(asset.FindBodyIndex(rig.Intern("PELVIS")) == 0); // Name 비교는 대소문자 무시
    CHECK(asset.FindBodyIndex(rig.Intern("tail")) == -1);
    CHECK(asset.FindBodyIndex(Name()) == -1);
    CHECK(asset.FindConstraintIndex(rig.Intern("head")) == 1);
    CHECK(asset.FindConstraintIndex(rig.Intern("pelvis")) == -1);
    CHECK(asset.IsCollisionEnabled(0, 1) && asset.IsCollisionEnabled(1, 0));
    CHECK(!asset.IsCollisionEnabled(0, 2) && !asset.IsCollisionEnabled(2, 0));
    CHECK(!asset.IsCollisionEnabled(1, 1));
    CHECK(asset.IsCollisionEnabled(-1, 0) && asset.IsCollisionEnabled(0, 3));
}

// 검증 양성: 기준 에셋, 형상 0개 body, 빈 에셋, 프로필 이름이 body·constraint마다 같아도 됨(한
// body·constraint 안에서만 하나), 끝값(각 한계 180도·restitution 1·끊김 문턱 0).
TEST(PhysicsAsset_ValidateAccepts) {
    AssetRig empty(0x9b10);
    REQUIRE(empty.Ready());
    CHECK(empty.Validate());

    AssetRig rig(0x9b11);
    REQUIRE(rig.Ready() && FillBaseline(rig));
    CHECK(rig.Validate());
    PhysicsAsset& asset = *rig.asset;
    CHECK(asset.bodies[2].geometry.spheres.IsEmpty() &&
          asset.bodies[2].geometry.capsules.IsEmpty());
    PhysicalAnimationProfile same;
    same.profileName = rig.Intern("Ragdoll");
    REQUIRE(asset.bodies[1].physicalAnimationProfiles.TryPushBack(same));
    ConstraintProfile sameJoint;
    sameJoint.profileName = rig.Intern("Loose");
    REQUIRE(asset.constraints[0].profiles.TryPushBack(sameJoint));
    asset.constraints[0].defaults.limits.twistLimitDegrees = ConstraintMaxAngularLimitDegrees;
    asset.constraints[0].defaults.limits.twistSoft.restitution = 1.0;
    asset.constraints[0].defaults.breaking.linearThreshold = 0.0;
    asset.constraints[0].defaults.drives.positionTarget = Vec3d(ConstraintMaxValue, 0.0, 0.0);
    PhysicsAssetBodyPair pair;
    pair.first = 1;
    pair.second = 2;
    REQUIRE(asset.collisionDisabledPairs.TryPushBack(pair));
    CHECK(rig.Validate());
}

// 검증 음성: 규칙마다 기준 에셋 하나를 어긴다(CorruptData, issue·번호).
TEST(PhysicsAsset_ValidateRejectsEachRule) {
    using Rig = AssetRig;
    CHECK(ExpectIssue(
        0x9b20,
        [](Rig& rig) noexcept {
            rig.asset->bodies[1].boneName = Name();
            return true;
        },
        PhysicsAssetIssue::EmptyBoneName, 1));
    CHECK(ExpectIssue(
        0x9b21,
        [](Rig& rig) noexcept {
            rig.asset->bodies[2].boneName = rig.Intern("Pelvis");
            return true;
        },
        PhysicsAssetIssue::DuplicateBone, 2, 0));
    CHECK(ExpectIssue(
        0x9b22,
        [](Rig& rig) noexcept {
            rig.asset->bodies[0].physicsType = static_cast<BodyPhysicsType>(3);
            return true;
        },
        PhysicsAssetIssue::BodyEnumValue, 0));
    CHECK(ExpectIssue(
        0x9b23,
        [](Rig& rig) noexcept {
            rig.asset->bodies[1].collisionResponse = static_cast<BodyCollisionResponse>(2);
            return true;
        },
        PhysicsAssetIssue::BodyEnumValue, 1));
    CHECK(ExpectIssue(
        0x9b24,
        [](Rig& rig) noexcept {
            rig.asset->bodies[1].geometry.spheres[0].radius = -1.0f;
            return true;
        },
        PhysicsAssetIssue::BodyGeometry, 1));
    CHECK(ExpectIssue(
        0x9b25,
        [](Rig& rig) noexcept {
            rig.asset->bodies[0].physicalAnimationProfiles[0].data.maxLinearForce = -1.0f;
            return true;
        },
        PhysicsAssetIssue::AnimationValue, 0, 0));
    CHECK(ExpectIssue(
        0x9b26,
        [](Rig& rig) noexcept {
            rig.asset->bodies[0].physicalAnimationProfiles[0].data.velocityStrength = FloatNaN();
            return true;
        },
        PhysicsAssetIssue::AnimationValue, 0, 0));
    CHECK(ExpectIssue(
        0x9b27,
        [](Rig& rig) noexcept {
            PhysicalAnimationProfile again;
            again.profileName = rig.Intern("ragdoll");
            return rig.asset->bodies[0].physicalAnimationProfiles.TryPushBack(again).IsOk();
        },
        PhysicsAssetIssue::DuplicateBodyProfile, 0, 1));
    CHECK(ExpectIssue(
        0x9b28,
        [](Rig& rig) noexcept {
            rig.asset->constraints[1].jointName = Name();
            return true;
        },
        PhysicsAssetIssue::EmptyJointName, 1));
    CHECK(ExpectIssue(
        0x9b29,
        [](Rig& rig) noexcept {
            rig.asset->constraints[0].parentBone = Name();
            return true;
        },
        PhysicsAssetIssue::EmptyConstraintBone, 0));
    CHECK(ExpectIssue(
        0x9b2a,
        [](Rig& rig) noexcept {
            rig.asset->constraints[0].childBone = Name();
            return true;
        },
        PhysicsAssetIssue::EmptyConstraintBone, 0));
    CHECK(ExpectIssue(
        0x9b2b,
        [](Rig& rig) noexcept {
            rig.asset->constraints[1].jointName = rig.Intern("spine");
            return true;
        },
        PhysicsAssetIssue::DuplicateJoint, 1, 0));
    CHECK(ExpectIssue(
        0x9b2c,
        [](Rig& rig) noexcept {
            rig.asset->constraints[0].childFrame.scale = Vec3d(2.0, 2.0, 2.0);
            return true;
        },
        PhysicsAssetIssue::ConstraintFrame, 0));
    CHECK(ExpectIssue(
        0x9b2d,
        [](Rig& rig) noexcept {
            rig.asset->constraints[1].parentFrame.translation.x = NaN();
            return true;
        },
        PhysicsAssetIssue::ConstraintFrame, 1));
    CHECK(ExpectIssue(
        0x9b38,
        [](Rig& rig) noexcept {
            // 길이 2인 회전(정규화되지 않음)
            rig.asset->constraints[0].parentFrame.rotation = Quatd(0.0, 0.0, 0.0, 2.0);
            return true;
        },
        PhysicsAssetIssue::ConstraintFrame, 0));
    CHECK(ExpectIssue(
        0x9b2e,
        [](Rig& rig) noexcept {
            rig.asset->constraints[0].defaults.limits.swing1LimitDegrees = 181.0;
            return true;
        },
        PhysicsAssetIssue::ConstraintValue, 0));
    CHECK(ExpectIssue(
        0x9b2f,
        [](Rig& rig) noexcept {
            rig.asset->constraints[0].defaults.drives.slerp.stiffness = -1.0;
            return true;
        },
        PhysicsAssetIssue::ConstraintValue, 0));
    CHECK(ExpectIssue(
        0x9b30,
        [](Rig& rig) noexcept {
            rig.asset->constraints[0].defaults.breaking.angularThreshold = NaN();
            return true;
        },
        PhysicsAssetIssue::ConstraintValue, 0));
    CHECK(ExpectIssue(
        0x9b31,
        [](Rig& rig) noexcept {
            rig.asset->constraints[1].profiles[0].values.limits.linearSoft.restitution = 1.5;
            return true;
        },
        PhysicsAssetIssue::ConstraintValue, 1, 0));
    CHECK(ExpectIssue(
        0x9b32,
        [](Rig& rig) noexcept {
            ConstraintProfile again;
            again.profileName = rig.Intern("Loose");
            return rig.asset->constraints[1].profiles.TryPushBack(again).IsOk();
        },
        PhysicsAssetIssue::DuplicateConstraintProfile, 1, 1));
    CHECK(ExpectIssue(
        0x9b33,
        [](Rig& rig) noexcept {
            rig.asset->collisionDisabledPairs[0].second = 3;
            return true;
        },
        PhysicsAssetIssue::PairRange, 0));
    CHECK(ExpectIssue(
        0x9b34,
        [](Rig& rig) noexcept {
            rig.asset->collisionDisabledPairs[0].first = 2;
            return true;
        },
        PhysicsAssetIssue::PairRange, 0));
    CHECK(ExpectIssue(
        0x9b35,
        [](Rig& rig) noexcept {
            rig.asset->collisionDisabledPairs[0].first = -1;
            return true;
        },
        PhysicsAssetIssue::PairRange, 0));
    CHECK(ExpectIssue(
        0x9b36,
        [](Rig& rig) noexcept {
            PhysicsAssetBodyPair pair;
            pair.first = 0;
            pair.second = 1;
            return rig.asset->collisionDisabledPairs.TryPushBack(pair).IsOk();
        },
        PhysicsAssetIssue::PairOrder, 1, 0));
    CHECK(ExpectIssue(
        0x9b37,
        [](Rig& rig) noexcept {
            PhysicsAssetBodyPair pair;
            pair.first = 0;
            pair.second = 2;
            return rig.asset->collisionDisabledPairs.TryPushBack(pair).IsOk();
        },
        PhysicsAssetIssue::PairOrder, 1, 0));
}

// 9.9.3절 PH9e4: 쿠킹 hull 수는 형식이 있으면 body convex 수, 없으면 0이다. 형식 없이 ref가 있는
// body, 형식이 있는데 convex 수와 다른 body는 CookedCollision(body 번호)이고, 형식만 있고 convex가
// 없는 에셋은 통과한다(convex마다 ref가 있는 경우는 쿠킹 처리기 시험이 로드로 본다).
TEST(PhysicsAsset_ValidateCookedCollision) {
    constexpr uint32 CookedLibraryVersion = 1;
    const BulkDataRef empty{};
    CHECK(ExpectIssue(
        0x9b40,
        [&empty](AssetRig& rig) noexcept {
            return rig.asset->bodies[1].cookedConvexes.TryPushBack(empty).IsOk();
        },
        PhysicsAssetIssue::CookedCollision, 1));
    CHECK(ExpectIssue(
        0x9b41,
        [&empty](AssetRig& rig) noexcept {
            rig.asset->cookedFormat.libraryVersion = CookedLibraryVersion;
            return rig.asset->bodies[2].cookedConvexes.TryPushBack(empty).IsOk();
        },
        PhysicsAssetIssue::CookedCollision, 2));

    AssetRig rig(0x9b42);
    REQUIRE(rig.Ready() && FillBaseline(rig));
    rig.asset->cookedFormat.libraryVersion = CookedLibraryVersion;
    CHECK(rig.Validate());
}

// 수 상한: body·constraint가 상한보다 많으면 TooManyBodies·TooManyConstraints(번호 없음), 상한과
// 같으면 그 규칙은 통과한다.
TEST(PhysicsAsset_ValidateCountLimits) {
    AssetRig rig(0x9b40);
    REQUIRE(rig.Ready());
    PhysicsAsset& asset = *rig.asset;
    for (uint32 index = 0; index < PhysicsAssetMaxConstraints; ++index) {
        PhysicsAssetConstraint constraint(rig.env.allocator);
        REQUIRE(asset.constraints.TryPushBack(Move(constraint)));
    }

    // 상한과 같으면 수 규칙은 통과하고 다음 규칙(빈 이름)에서 걸린다.
    PhysicsAssetDiagnostic failure;
    CHECK(!rig.Validate(&failure));
    CHECK(failure.issue == PhysicsAssetIssue::EmptyJointName && failure.index == 0);
    PhysicsAssetConstraint extra(rig.env.allocator);
    REQUIRE(asset.constraints.TryPushBack(Move(extra)));
    failure = PhysicsAssetDiagnostic{};
    CHECK(!rig.Validate(&failure));
    CHECK(failure.issue == PhysicsAssetIssue::TooManyConstraints &&
          failure.index == PhysicsAssetNoIndex);

    // body도 상한과 같으면 수 규칙은 통과하고 다음 규칙(같은 뼈 이름 — 번호 1)에서 걸린다.
    AssetRig many(0x9b41);
    REQUIRE(many.Ready());
    for (uint32 index = 0; index < PhysicsAssetMaxBodies; ++index) {
        REQUIRE(many.AddBody("bone") >= 0);
    }

    failure = PhysicsAssetDiagnostic{};
    CHECK(!many.Validate(&failure));
    CHECK(failure.issue == PhysicsAssetIssue::DuplicateBone && failure.index == 1 &&
          failure.related == 0);
    REQUIRE(many.AddBody("bone") >= 0);
    failure = PhysicsAssetDiagnostic{};
    CHECK(!many.Validate(&failure));
    CHECK(failure.issue == PhysicsAssetIssue::TooManyBodies &&
          failure.index == PhysicsAssetNoIndex);
}

// 패키지 왕복(에디터·쿠킹): body 값·형상(볼록 bulk 포함)·물리 재질 참조·BodySettings·프로필,
// constraint frame·기본 값·프로필, 쌍, notForDedicatedServer. 다시 쓴 byte가 같고 읽은 에셋이
// 검증을 통과한다.
TEST(PhysicsAsset_PackageRoundTripResaveIdentical) {
    const PackageKind kinds[] = {PackageKind::Editor, PackageKind::Cooked};
    for (PackageKind kind : kinds) {
        AssetRig rig(0x9b50, kind);
        REQUIRE(rig.Ready() && FillBaseline(rig));
        ObjectRegistry& registry = *rig.env.source;
        PhysicsAsset& asset = *rig.asset;
        // 재질은 다른 패키지의 대표 에셋이다(Hard import — 먼저 올리고 resolver로 잇는다).
        auto materialPackage = NewPackage(registry, registry.OwnerAccess(),
                                          asset_test::FixedId(MaterialPackageId), kind);
        REQUIRE(materialPackage);
        const ObjectHandle material = asset_test::Make<PhysicalMaterial>(
            registry, PhysicalMaterialType(), materialPackage.Value().Handle(), "");
        REQUIRE(!material.IsNull());
        // 원소 안 참조 쓰기는 owner Borrow 안에서 한다.
        REQUIRE(asset_test::WithBorrow<PhysicsAsset>(
            registry, rig.handle, [&](PhysicsAsset& value) noexcept {
                auto set =
                    registry.SetElementReference(registry.OwnerAccess(), rig.handle, value.bodies,
                                                 1, value.bodies[1].physicalMaterial, material);
                if (!set) {
                    printf("SetElementReference: %s\n", ErrorCodeName(set.Error()));
                }

                return set.IsOk();
            }));
        MemoryBulkSource bulk(rig.env.allocator);
        ConvexGeometry hull(rig.env.allocator);
        const Vec3d corners[] = {Vec3d(0.0, 0.0, 0.0), Vec3d(10.0, 0.0, 0.0), Vec3d(0.0, 10.0, 0.0),
                                 Vec3d(0.0, 0.0, 10.0)};
        REQUIRE(hull.vertices.TryAppend(Span<const Vec3d>(corners, 4)));
        CollisionConvex convex;
        REQUIRE(StoreConvexGeometry(hull, bulk, convex));
        REQUIRE(asset.bodies[2].geometry.convexes.TryPushBack(convex));
        asset.bodies[0].physicsType = BodyPhysicsType::Kinematic;
        asset.bodies[1].collisionResponse = BodyCollisionResponse::Disabled;
        asset.bodies[1].considerForBounds = false;
        asset.bodies[2].skipScaleFromAnimation = true;
        asset.bodies[0].settings.linearDamping = 0.5f;
        asset.bodies[0].settings.overrideMass = true;
        asset.constraints[0].childFrame.translation = Vec3d(1.0, 2.0, 3.0);
        asset.constraints[0].parentFrame.rotation = Rotator<double>(0.0, 90.0, 0.0).ToQuaternion();
        asset.constraints[0].defaults.disableCollision = true;
        asset.constraints[0].defaults.limits.twist = ConstraintMotion::Limited;
        asset.constraints[0].defaults.drives.slerp.stiffness = 250.0;
        asset.constraints[1].defaults.breaking.linearBreakable = true;
        asset.notForDedicatedServer = true;
        PackageWriteOptions options =
            kind == PackageKind::Cooked ? asset_test::CookedOptions() : asset_test::EditorOptions();
        options.bulkSource = &bulk;
        Array<uint8> first = asset_test::Write(rig.env.allocator, registry, rig.package, options);
        REQUIRE(!first.IsEmpty());
        const Array<uint8> again =
            asset_test::Write(rig.env.allocator, registry, rig.package, options);
        CHECK(asset_test::SameBytes(first.View(), again.View()));
        PackageWriteOptions materialOptions =
            kind == PackageKind::Cooked ? asset_test::CookedOptions() : asset_test::EditorOptions();
        Array<uint8> materialBytes = asset_test::Write(
            rig.env.allocator, registry, materialPackage.Value().Handle(), materialOptions);
        REQUIRE(!materialBytes.IsEmpty());
        asset_test::TestResolver resolver;
        RootRef<Object> materialRoots[1];
        ObjectHandle materialHandles[1];
        Array<uint8> materialFiles[1] = {Move(materialBytes)};
        REQUIRE(asset_test::LoadAll(rig.env, *rig.env.target, materialFiles, kind, nullptr,
                                    materialRoots, materialHandles));
        resolver.Add(asset_test::FixedId(MaterialPackageId), materialHandles[0]);
        Array<uint8> files[1] = {asset_test::Copy(rig.env.allocator, first.View())};
        RootRef<Object> roots[1];
        ObjectHandle handles[1];
        REQUIRE(
            asset_test::LoadAll(rig.env, *rig.env.target, files, kind, &resolver, roots, handles));
        ObjectRegistry& target = *rig.env.target;
        auto found = target.FindObject(target.OwnerAccess(), handles[0], StringView());
        REQUIRE(found);
        PhysicsAsset* loaded = asset_test::Pointer<PhysicsAsset>(target, found.Value());
        Package* loadedPackage = asset_test::Pointer<Package>(target, handles[0]);
        REQUIRE(loaded != nullptr && loadedPackage != nullptr);
        CHECK(ValidatePhysicsAsset(*loaded, *loadedPackage, rig.env.allocator));
        REQUIRE(loaded->bodies.Size() == 3 && loaded->constraints.Size() == 2 &&
                loaded->collisionDisabledPairs.Size() == 1);
        CHECK(loaded->bodies[0].boneName == rig.Intern("pelvis"));
        CHECK(loaded->bodies[0].physicsType == BodyPhysicsType::Kinematic);
        CHECK(loaded->bodies[1].collisionResponse == BodyCollisionResponse::Disabled);
        CHECK(!loaded->bodies[1].considerForBounds && loaded->bodies[2].skipScaleFromAnimation);
        CHECK(loaded->bodies[0].settings.linearDamping == 0.5f &&
              loaded->bodies[0].settings.overrideMass);
        CHECK(loaded->bodies[0].geometry.capsules.Size() == 1 &&
              loaded->bodies[0].geometry.capsules[0].length == 20.0f);
        REQUIRE(loaded->bodies[0].physicalAnimationProfiles.Size() == 1);
        CHECK(loaded->bodies[0].physicalAnimationProfiles[0].profileName == rig.Intern("Ragdoll") &&
              loaded->bodies[0].physicalAnimationProfiles[0].data.orientationStrength == 1000.0f);
        CHECK(loaded->bodies[0].physicalMaterial.Handle().IsNull());
        const ObjectHandle loadedMaterial = loaded->bodies[1].physicalMaterial.Handle();
        CHECK(!loadedMaterial.IsNull() &&
              asset_test::Pointer<PhysicalMaterial>(target, loadedMaterial) != nullptr);
        REQUIRE(loaded->bodies[2].geometry.convexes.Size() == 1);
        ConvexGeometry points(rig.env.allocator);
        REQUIRE(LoadConvexGeometry(loaded->bodies[2].geometry.convexes[0], *loadedPackage, points));
        CHECK(points.vertices.Size() == 4 && points.vertices[1].x == 10.0);
        const PhysicsAssetConstraint& joint = loaded->constraints[0];
        CHECK(joint.jointName == rig.Intern("spine") && joint.childBone == rig.Intern("spine") &&
              joint.parentBone == rig.Intern("pelvis"));
        CHECK(platform::MemoryEquals(&joint.childFrame, &asset.constraints[0].childFrame,
                                     sizeof(Transform)));
        CHECK(platform::MemoryEquals(&joint.parentFrame, &asset.constraints[0].parentFrame,
                                     sizeof(Transform)));
        CHECK(joint.defaults.disableCollision &&
              joint.defaults.limits.twist == ConstraintMotion::Limited &&
              joint.defaults.drives.slerp.stiffness == 250.0);
        CHECK(loaded->constraints[1].defaults.breaking.linearBreakable);
        REQUIRE(loaded->constraints[1].profiles.Size() == 1);
        CHECK(loaded->constraints[1].profiles[0].profileName == rig.Intern("Loose") &&
              loaded->constraints[1].profiles[0].values.limits.swing1 == ConstraintMotion::Free);
        CHECK(loaded->collisionDisabledPairs[0].first == 0 &&
              loaded->collisionDisabledPairs[0].second == 2);
        CHECK(loaded->notForDedicatedServer);
        CHECK(loaded->FindBodyIndex(rig.Intern("head")) == 2 && !loaded->IsCollisionEnabled(2, 0));
        auto contents =
            ReadPackage(rig.env.allocator, first.View(), asset_test::LoadOptions(kind).read);
        REQUIRE(contents);
        const Array<uint8> resaved =
            asset_test::ResaveAsRead(rig.env.allocator, target, handles[0], contents.Value());
        CHECK(asset_test::SameBytes(first.View(), resaved.View()));
    }
}

// 볼록 형상 bulk 손상: 점 bulk 길이가 원소 크기의 배수가 아니면 BodyGeometry(CorruptData)이고 형상
// 진단은 BulkLength다.
TEST(PhysicsAsset_ValidateRejectsCorruptConvexBulk) {
    AssetRig rig(0x9b60);
    REQUIRE(rig.Ready() && FillBaseline(rig));
    ObjectRegistry& registry = *rig.env.source;
    MemoryBulkSource bulk(rig.env.allocator);
    Array<uint8> bytes(rig.env.allocator);
    REQUIRE(bytes.TryResize(CollisionVertexBytes * 4 + 1));
    auto ref = bulk.Add(Move(bytes));
    REQUIRE(ref);
    CollisionConvex convex;
    convex.vertices = ref.Value();
    REQUIRE(rig.asset->bodies[1].geometry.convexes.TryPushBack(convex));
    PackageWriteOptions options = asset_test::EditorOptions();
    options.bulkSource = &bulk;
    Array<uint8> first = asset_test::Write(rig.env.allocator, registry, rig.package, options);
    REQUIRE(!first.IsEmpty());
    Array<uint8> files[1] = {asset_test::Copy(rig.env.allocator, first.View())};
    RootRef<Object> roots[1];
    ObjectHandle handles[1];
    REQUIRE(asset_test::LoadAll(rig.env, *rig.env.target, files, PackageKind::Editor, nullptr,
                                roots, handles));
    ObjectRegistry& target = *rig.env.target;
    auto found = target.FindObject(target.OwnerAccess(), handles[0], StringView());
    REQUIRE(found);
    PhysicsAsset* loaded = asset_test::Pointer<PhysicsAsset>(target, found.Value());
    Package* loadedPackage = asset_test::Pointer<Package>(target, handles[0]);
    REQUIRE(loaded != nullptr && loadedPackage != nullptr);
    PhysicsAssetDiagnostic failure;
    auto valid = ValidatePhysicsAsset(*loaded, *loadedPackage, rig.env.allocator, &failure);
    CHECK(!valid && valid.Error() == ErrorCode::CorruptData);
    CHECK(failure.issue == PhysicsAssetIssue::BodyGeometry && failure.index == 1);
    CHECK(failure.collision.issue == CollisionIssue::BulkLength);
}

// 진단 이름: 모든 issue에 이름이 있고 모르는 값은 "Unknown"이다.
TEST(PhysicsAsset_IssueNames) {
    const PhysicsAssetIssue issues[] = {PhysicsAssetIssue::None,
                                        PhysicsAssetIssue::TooManyBodies,
                                        PhysicsAssetIssue::EmptyBoneName,
                                        PhysicsAssetIssue::DuplicateBone,
                                        PhysicsAssetIssue::BodyEnumValue,
                                        PhysicsAssetIssue::BodyGeometry,
                                        PhysicsAssetIssue::AnimationValue,
                                        PhysicsAssetIssue::DuplicateBodyProfile,
                                        PhysicsAssetIssue::TooManyConstraints,
                                        PhysicsAssetIssue::EmptyJointName,
                                        PhysicsAssetIssue::EmptyConstraintBone,
                                        PhysicsAssetIssue::DuplicateJoint,
                                        PhysicsAssetIssue::ConstraintFrame,
                                        PhysicsAssetIssue::ConstraintValue,
                                        PhysicsAssetIssue::DuplicateConstraintProfile,
                                        PhysicsAssetIssue::PairRange,
                                        PhysicsAssetIssue::PairOrder,
                                        PhysicsAssetIssue::CookedCollision};
    for (PhysicsAssetIssue issue : issues) {
        CHECK(StringView(PhysicsAssetIssueName(issue)) != StringView("Unknown"));
    }

    CHECK(StringView(PhysicsAssetIssueName(static_cast<PhysicsAssetIssue>(200))) ==
          StringView("Unknown"));
}

} // namespace physics_asset_tests_file
