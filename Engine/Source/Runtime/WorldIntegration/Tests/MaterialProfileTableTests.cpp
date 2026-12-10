#include <AssetRuntime/Tests/AssetTestSupport.h>
#include <Core/Memory/SystemAllocator.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <Material/MaterialBase.generated.h>
#include <Material/MaterialInstance.generated.h>
#include <Material/MaterialInstance.h>
#include <Material/MaterialModule.h>
#include <Material/MaterialReferenceTables.h>
#include <Material/SubsurfaceProfile.generated.h>
#include <Material/SubsurfaceProfile.h>
#include <Object/ConstructionContext.h>
#include <TestSupport/Test.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>
#include <WorldIntegration/Materials/MaterialProfileTable.h>

// 렌더 머티리얼 subsurface profile 표 시험이다(Docs/Design/Renderer 32.6.12절 RS9b1b4a —
// MaterialRenderCache가 쓰는 칸·override 풀기).
using namespace rocks;

namespace material_profile_table_tests_file {

// 에셋 번호다(패키지 id).
constexpr uint64 RootId = 0x9a0;
constexpr uint64 OverrideInstanceId = 0x9a1;
constexpr uint64 InheritInstanceId = 0x9a2;
constexpr uint64 ClearInstanceId = 0x9a3;
constexpr uint64 ProfileAId = 0x9a4;
constexpr uint64 ProfileBId = 0x9a5;
constexpr uint64 TextureId = 0x9a6;
// profile마다 다른 평균 자유 경로 거리다(값 복사 확인).
constexpr float ProfileADistance = 0.25f;
constexpr float ProfileBDistance = 0.75f;

// 패키지와 대표 에셋 T(Id() = 패키지 id)를 한 트랜잭션으로 만든다.
template <class T>
ObjectHandle MakeProfileAsset(asset_test::AssetEnv& env, uint64 id,
                              RootRef<Object>& package) noexcept {
    ObjectRegistry& source = *env.source;
    ConstructionContext transaction(source, source.OwnerAccess());
    auto made = NewPackage(transaction, asset_test::FixedId(id), PackageKind::Editor);
    if (!made) {
        return ObjectHandle{};
    }

    auto asset = NewRepresentativeAsset(transaction, made.Value(), GeneratedType<T>::Id());
    if (!asset) {
        return ObjectHandle{};
    }

    auto root = transaction.Commit();
    if (!root) {
        return ObjectHandle{};
    }

    package = Move(root.Value());
    return asset.Value();
}

bool SetDistance(ObjectRegistry& source, ObjectHandle profile, float distance) noexcept {
    return asset_test::WithBorrow<SubsurfaceProfile>(
        source, profile, [distance](SubsurfaceProfile& value) noexcept {
            value.settings.meanFreePathDistance = distance;
            return true;
        });
}

// instance의 부모를 parent로 두고, overrideProfile이 참이면 profile override를 profile로 둔다
// (null이면 override 없음 — 부모의 override를 끊는다).
bool MakeChild(ObjectRegistry& source, ObjectHandle instance, ObjectHandle parent,
               bool overrideProfile, ObjectHandle profile) noexcept {
    const ObjectAccessContext access = source.OwnerAccess();
    return asset_test::WithBorrow<MaterialInstance>(
        source, instance, [&](MaterialInstance& value) noexcept {
            if (!source.SetReference(access, instance, value.parent, parent)) {
                return false;
            }

            value.overrideSubsurfaceProfile = overrideProfile;
            return profile.IsNull() ||
                   source.SetReference(access, instance, value.subsurfaceProfileOverride, profile)
                       .IsOk();
        });
}

// 루트 Material(profile 칸 A·B)과 인스턴스 셋(B override, 그 자식 — 상속, 그 자식의 자식 — override
// 끊기)이다.
struct ProfileScene {
    explicit ProfileScene(asset_test::AssetEnv& env) noexcept : env(env) {
    }

    bool Make() noexcept {
        ObjectRegistry& source = *env.source;
        const ObjectAccessContext access = source.OwnerAccess();
        root = MakeProfileAsset<Material>(env, RootId, packages[0]);
        overrideInstance = MakeProfileAsset<MaterialInstance>(env, OverrideInstanceId, packages[1]);
        inheritInstance = MakeProfileAsset<MaterialInstance>(env, InheritInstanceId, packages[2]);
        clearInstance = MakeProfileAsset<MaterialInstance>(env, ClearInstanceId, packages[3]);
        profileA = MakeProfileAsset<SubsurfaceProfile>(env, ProfileAId, packages[4]);
        profileB = MakeProfileAsset<SubsurfaceProfile>(env, ProfileBId, packages[5]);
        texture = MakeProfileAsset<Texture2D>(env, TextureId, packages[6]);
        if (root.IsNull() || overrideInstance.IsNull() || inheritInstance.IsNull() ||
            clearInstance.IsNull() || profileA.IsNull() || profileB.IsNull() || texture.IsNull()) {
            return false;
        }

        return SetDistance(source, profileA, ProfileADistance) &&
               SetDistance(source, profileB, ProfileBDistance) &&
               asset_test::WithBorrow<Material>(
                   source, root,
                   [&](Material& value) noexcept {
                       return source.AddReference(access, root, value.subsurfaceProfiles, profileA)
                                  .IsOk() &&
                              source.AddReference(access, root, value.subsurfaceProfiles, profileB)
                                  .IsOk();
                   }) &&
               MakeChild(source, overrideInstance, root, true, profileB) &&
               MakeChild(source, inheritInstance, overrideInstance, false, ObjectHandle{}) &&
               MakeChild(source, clearInstance, inheritInstance, true, ObjectHandle{});
    }

    // material의 artifact 주인 번호 공간(인스턴스는 static 변형이 없어 루트) profile 표로 만든다.
    Result<void> Build(ObjectHandle material, MaterialProfileTable& out) noexcept {
        ObjectRegistry& source = *env.source;
        const ObjectAccessContext access = source.OwnerAccess();
        MaterialReferenceTables owner(allocator);
        if (auto tables = ResolveMaterialReferenceTables(source, access, root, owner); !tables) {
            return tables;
        }

        return BuildMaterialProfileTable(source, access, owner.subsurfaceProfiles.View(), material,
                                         out);
    }

    asset_test::AssetEnv& env;
    SystemAllocator allocator;
    RootRef<Object> packages[7];
    ObjectHandle root;
    ObjectHandle overrideInstance;
    ObjectHandle inheritInstance;
    ObjectHandle clearInstance;
    ObjectHandle profileA;
    ObjectHandle profileB;
    ObjectHandle texture;
};

// 루트는 칸 A·B(값 복사)이고 override가 없다. override 인스턴스는 칸이 그대로이고 override가 B다.
// 그 자식은 부모의 override를 물려받고, override를 켜고 null을 둔 손자는 override가 없다.
TEST(WorldIntegration_MaterialProfileTableSlotsAndOverride) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready());
    REQUIRE(RegisterMaterialTypes(env.modules));
    ProfileScene scene(env);
    REQUIRE(scene.Make());
    MaterialProfileTable table(scene.allocator);

    REQUIRE(scene.Build(scene.root, table));
    REQUIRE(table.assets.Size() == 2 && table.settings.Size() == 2);
    CHECK(table.assets[0] == asset_test::FixedId(ProfileAId));
    CHECK(table.assets[1] == asset_test::FixedId(ProfileBId));
    CHECK(table.settings[0].meanFreePathDistance == ProfileADistance);
    CHECK(table.settings[1].meanFreePathDistance == ProfileBDistance);
    CHECK(table.overrideProfile.IsNull());

    REQUIRE(scene.Build(scene.overrideInstance, table));
    REQUIRE(table.assets.Size() == 2);
    CHECK(table.assets[0] == asset_test::FixedId(ProfileAId));
    CHECK(table.overrideProfile == asset_test::FixedId(ProfileBId));
    CHECK(table.overrideSettings.meanFreePathDistance == ProfileBDistance);

    REQUIRE(scene.Build(scene.inheritInstance, table));
    CHECK(table.overrideProfile == asset_test::FixedId(ProfileBId));

    REQUIRE(scene.Build(scene.clearInstance, table));
    CHECK(table.assets.Size() == 2);
    CHECK(table.overrideProfile.IsNull());
}

// null 칸은 NotFound, profile이 아닌 객체는 실패이고, 실패하면 표가 비어 있다(앞서 채운 표도
// 지운다 — 캐시는 그 머티리얼을 Failed로 둔다).
TEST(WorldIntegration_MaterialProfileTableRejectsBrokenSlots) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready());
    REQUIRE(RegisterMaterialTypes(env.modules));
    ProfileScene scene(env);
    REQUIRE(scene.Make());
    ObjectRegistry& source = *env.source;
    const ObjectAccessContext access = source.OwnerAccess();
    MaterialProfileTable table(scene.allocator);
    REQUIRE(scene.Build(scene.overrideInstance, table));
    REQUIRE(table.assets.Size() == 2 && !table.overrideProfile.IsNull());

    const ObjectHandle nullSlot[2] = {scene.profileA, ObjectHandle{}};
    auto missing = BuildMaterialProfileTable(source, access, Span<const ObjectHandle>(nullSlot, 2),
                                             scene.overrideInstance, table);
    REQUIRE(!missing);
    CHECK(missing.Error() == ErrorCode::NotFound);
    CHECK(table.assets.IsEmpty() && table.settings.IsEmpty() && table.overrideProfile.IsNull());

    const ObjectHandle wrongType[1] = {scene.texture};
    auto wrong = BuildMaterialProfileTable(source, access, Span<const ObjectHandle>(wrongType, 1),
                                           scene.root, table);
    CHECK(!wrong);
    CHECK(table.assets.IsEmpty());

    // 칸이 없는 머티리얼도 override는 푼다(override 인스턴스).
    auto empty = BuildMaterialProfileTable(source, access, Span<const ObjectHandle>(),
                                           scene.overrideInstance, table);
    REQUIRE(empty);
    CHECK(table.assets.IsEmpty());
    CHECK(table.overrideProfile == asset_test::FixedId(ProfileBId));
}

} // namespace material_profile_table_tests_file
