// 뼈 body 재질 순서 시험이다(Docs/Design/PhysicsModule 9.9.12절 PH9e13a·b): body override →
// 컴포넌트 override → physics asset body 재질 → 슬롯 0 머티리얼 물리 재질 → 기본(UE
// GetSimplePhysicalMaterial). 등록 중
// 슬롯 0 물리 재질이 바뀌면 슬롯 0을 따르는 뼈 body가 모두 새 접촉 값이고 질량은 그대로다. 로더
// 경로(메시 슬롯 읽기·override 머티리얼 대기)는 SkeletalMeshPhysicsLoadTests가 본다.
#include "SkeletalMeshPerPolyTestSupport.h"

namespace rocks::test::skeletal_mesh_physics_material_tests_file {

using ragdoll_test_support::ArmBody;
using ragdoll_test_support::BoneSpacing;
using ragdoll_test_support::EmptyActor;
using ragdoll_test_support::HandBody;
using ragdoll_test_support::Ragdoll;
using ragdoll_test_support::RootBody;
using skeletal_mesh_per_poly_test_support::ApplyPerPolyMesh;
using skeletal_mesh_per_poly_test_support::SpawnPerPoly;
using skinned_mesh_component_tests_file::ErrorOf;

namespace {

// 재질 에셋 id다(슬롯 0 메시 머티리얼 물리 재질, root body 재질, 컴포넌트 override, override
// 머티리얼과 그 물리 재질).
constexpr AssetId SlotAsset{Guid{0x534b4d4154000000ull, 1}};
constexpr AssetId BodyAsset{Guid{0x534b4d4154000000ull, 2}};
constexpr AssetId OverrideAsset{Guid{0x534b4d4154000000ull, 3}};
constexpr AssetId SlotMaterialAsset{Guid{0x534b4d4154000000ull, 4}};
constexpr AssetId SlotOverrideAsset{Guid{0x534b4d4154000000ull, 5}};
constexpr AssetId BodyOverrideAsset{Guid{0x534b4d4154000000ull, 6}};
// 새 슬롯 물리 재질 밀도(g/cm³ — 기본의 10배, 접촉 값만 넣으면 질량이 그대로다)다.
constexpr double DenseDensity = 10.0;
// 뼈 위에서 아래로 쏘는 trace 높이(cm)다.
constexpr double TraceReach = 50.0;

// 뼈 x 자리를 위에서 아래로 질의해 맞힌 body 번호와 물리 재질을 읽는다(못 맞히면 거짓).
bool TraceBone(Ragdoll& rig, double x, HitResult& hit) noexcept {
    QueryParams params;
    params.returnPhysicalMaterial = true;
    return LineTraceFirst(*rig.fixture.world, Vec3d(x, 0.0, TraceReach), Vec3d(x, 0.0, -TraceReach),
                          QueryFilter::ByChannel(CollisionChannel::Visibility), params, hit);
}

// body 번호 item 뼈를 맞혀 그 물리 재질이다(다른 body를 맞히거나 못 맞히면 null).
AssetId BoneMaterial(Ragdoll& rig, int32 item) noexcept {
    const double x = item == RootBody ? 0.0 : item == ArmBody ? BoneSpacing : BoneSpacing * 2.0;
    HitResult hit;
    return TraceBone(rig, x, hit) && hit.item == item ? hit.physicalMaterial : AssetId{};
}

// root body에만 body 재질을 둔 physics asset 사본과 슬롯 0 재질로 래그돌 컴포넌트를 만든다.
// armOverride면 arm body에 body override BodyOverrideAsset을 둔다. setup은 메시를 넣기 전에
// 부른다.
template <class Setup>
ObjectHandle SpawnWithMaterials(Ragdoll& rig, Setup&& setup, bool armOverride = false) noexcept {
    SharedPtr<PhysicsAssetShared> physics = rig.MakeMutablePhysics();
    if (!physics) {
        return {};
    }

    physics->bodies[static_cast<usize>(RootBody)].material.source = BodyAsset;
    if (armOverride &&
        !physics->bodies[static_cast<usize>(ArmBody)].settings.physMaterialOverride.TryAssign(
            BodyOverrideAsset, {})) {
        return {};
    }
    BodyMaterial slots[1];
    slots[0].source = SlotAsset;
    return SpawnPerPoly(rig, false, false, SharedPtr<const PhysicsAssetShared>(Move(physics)),
                        setup, Span<const BodyMaterial>(slots));
}

SoftObjectRef<Object> PhysicalRef(Allocator& allocator, AssetId asset) noexcept {
    SoftObjectRef<Object> value(allocator);
    if (!asset.IsNull()) {
        (void)value.TryAssign(asset, {});
    }

    return value;
}

} // namespace

// body 재질이 없는 뼈 body(arm·hand)는 슬롯 0 물리 재질이고 body 재질이 있는 root는 그것이다(UE
// BodySetup PhysMaterial → GetMaterial(0)). 컴포넌트 override가 오면 모든 body가 override이고,
// 지우면 다시 body 재질·슬롯 0이다.
TEST(SkeletalPhysics_MaterialOrder) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = SpawnWithMaterials(rig, [](SkeletalMeshComponent&) noexcept {});
    REQUIRE(!mesh.IsNull());
    CHECK(BoneMaterial(rig, ArmBody) == SlotAsset);
    CHECK(BoneMaterial(rig, HandBody) == SlotAsset);
    CHECK(BoneMaterial(rig, RootBody) == BodyAsset);

    BodyMaterial overridden;
    overridden.source = OverrideAsset;
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        CHECK(component.GetBodyMaterial().source == SlotAsset);
        CHECK(component.SetPhysMaterialOverride(PhysicalRef(rig.fixture.allocator, OverrideAsset)));
        CHECK(component.ApplyOverrideBodyMaterial(OverrideAsset, &overridden));
    });
    CHECK(BoneMaterial(rig, ArmBody) == OverrideAsset);
    CHECK(BoneMaterial(rig, RootBody) == OverrideAsset);

    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        CHECK(component.SetPhysMaterialOverride(PhysicalRef(rig.fixture.allocator, AssetId{})));
    });
    CHECK(BoneMaterial(rig, ArmBody) == SlotAsset);
    CHECK(BoneMaterial(rig, RootBody) == BodyAsset);
}

// 등록 중 override 머티리얼 0의 물리 재질을 받으면(이 rig에는 로더가 없어 요청은 곧바로 실패하고
// 메시 슬롯 재질로 만든다 — 늦게 받은 값으로 넣는다) 슬롯 0을 따르는 arm·hand가 새 재질이고 body
// 재질이 있는 root는 그대로다. 접촉 값만 바꿔 밀도가 달라도 질량은 그대로다(UE SetMaterial →
// UpdatePhysicalMaterials — Rocks는 루트 body만이 아니라 모든 뼈 body, 9.8절 차이).
TEST(SkeletalPhysics_MaterialSlotChangeKeepsMass) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    SoftObjectRef<MaterialBase> slotMaterial(rig.fixture.allocator);
    REQUIRE(slotMaterial.TryAssign(SlotMaterialAsset, {}));
    const ObjectHandle mesh =
        SpawnWithMaterials(rig, [&](SkeletalMeshComponent& component) noexcept {
            CHECK(component.SetMaterial(0, slotMaterial));
        });
    REQUIRE(!mesh.IsNull());
    CHECK(BoneMaterial(rig, ArmBody) == SlotAsset);

    float mass = 0.0f;
    BodyMaterial dense;
    dense.source = SlotOverrideAsset;
    dense.density = DenseDensity;
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        mass = component.GetMass();
        CHECK(mass > 0.0f);
        CHECK(component.ApplyOverrideMaterialPhysics(0, SlotMaterialAsset, &dense));
        CHECK(component.GetBodyMaterial().source == SlotOverrideAsset);
    });
    CHECK(BoneMaterial(rig, ArmBody) == SlotOverrideAsset);
    CHECK(BoneMaterial(rig, HandBody) == SlotOverrideAsset);
    CHECK(BoneMaterial(rig, RootBody) == BodyAsset);
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        CHECK(component.GetMass() == mass);
    });

    // 컴포넌트 override가 있으면 슬롯이 바뀌어도 모든 body가 override 그대로다.
    BodyMaterial overridden;
    overridden.source = OverrideAsset;
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        CHECK(component.SetPhysMaterialOverride(PhysicalRef(rig.fixture.allocator, OverrideAsset)));
        CHECK(component.ApplyOverrideBodyMaterial(OverrideAsset, &overridden));
        CHECK(component.ApplyOverrideMaterialPhysics(0, SlotMaterialAsset, nullptr));
    });
    CHECK(BoneMaterial(rig, ArmBody) == OverrideAsset);
    CHECK(BoneMaterial(rig, RootBody) == OverrideAsset);
}

// body override가 맨 앞이다(UE BodyInstance PhysMaterialOverride — 9.9.12절 PH9e13b). 이 rig에는
// 로더가 없어 요청은 곧바로 실패하고(그 override 없이 만든다) 값은 늦게 받은 값으로 넣는다: 물리
// 상태가 있으면 그 body만 새 재질이고, 컴포넌트 override가 와도 그 body는 body override다. 다른
// 에셋·범위 밖 index는 거부한다.
TEST(SkeletalPhysics_MaterialBodyOverrideFirst) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = SpawnWithMaterials(rig, [](SkeletalMeshComponent&) noexcept {}, true);
    REQUIRE(!mesh.IsNull());
    CHECK(BoneMaterial(rig, ArmBody) == SlotAsset);

    BodyMaterial own;
    own.source = BodyOverrideAsset;
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        CHECK(!component.IsBodyOverrideLoadPending());
        CHECK(ErrorOf(component.ApplyBodyOverrideMaterial(1, BodyOverrideAsset, &own)) ==
              ErrorCode::InvalidArgument);
        CHECK(ErrorOf(component.ApplyBodyOverrideMaterial(0, OverrideAsset, &own)) ==
              ErrorCode::InvalidArgument);
        CHECK(component.ApplyBodyOverrideMaterial(0, BodyOverrideAsset, &own));
    });
    CHECK(BoneMaterial(rig, ArmBody) == BodyOverrideAsset);
    CHECK(BoneMaterial(rig, HandBody) == SlotAsset);
    CHECK(BoneMaterial(rig, RootBody) == BodyAsset);

    BodyMaterial overridden;
    overridden.source = OverrideAsset;
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        CHECK(component.SetPhysMaterialOverride(PhysicalRef(rig.fixture.allocator, OverrideAsset)));
        CHECK(component.ApplyOverrideBodyMaterial(OverrideAsset, &overridden));
    });
    CHECK(BoneMaterial(rig, ArmBody) == BodyOverrideAsset);
    CHECK(BoneMaterial(rig, HandBody) == OverrideAsset);
    CHECK(BoneMaterial(rig, RootBody) == OverrideAsset);
}

// 등록하기 전에 메시 사본을 넣은 컴포넌트도 등록할 때 body override를 맞춘다.
TEST(SkeletalPhysics_MaterialBodyOverrideBeforeRegister) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    SharedPtr<PhysicsAssetShared> physics = rig.MakeMutablePhysics();
    REQUIRE(physics);
    REQUIRE(physics->bodies[static_cast<usize>(ArmBody)].settings.physMaterialOverride.TryAssign(
        BodyOverrideAsset, {}));
    World& world = *rig.fixture.world;
    auto spawned = world.SpawnActorDeferred<EmptyActor>();
    REQUIRE(spawned);
    auto added = world.AddComponent<SkeletalMeshComponent>(spawned.Value());
    REQUIRE(added);
    const ObjectHandle mesh = added.Value();
    BodyMaterial slots[1];
    slots[0].source = SlotAsset;
    REQUIRE(ApplyPerPolyMesh(rig, mesh, false, SharedPtr<const PhysicsAssetShared>(Move(physics)),
                             Span<const BodyMaterial>(slots), {}));
    REQUIRE(world.FinishSpawning(spawned.Value()));
    CHECK(BoneMaterial(rig, ArmBody) == SlotAsset);

    BodyMaterial own;
    own.source = BodyOverrideAsset;
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        CHECK(component.ApplyBodyOverrideMaterial(0, BodyOverrideAsset, &own));
    });
    CHECK(BoneMaterial(rig, ArmBody) == BodyOverrideAsset);
    CHECK(BoneMaterial(rig, HandBody) == SlotAsset);
}

} // namespace rocks::test::skeletal_mesh_physics_material_tests_file
