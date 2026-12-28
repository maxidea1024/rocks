#include <AssetRuntime/Tests/AssetTestSupport.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <Material/MaterialBase.generated.h>
#include <Material/MaterialInstance.generated.h>
#include <Material/MaterialInstance.h>
#include <Material/MaterialModule.h>
#include <Material/MaterialReferenceTables.h>
#include <Material/SpecularProfile.generated.h>
#include <Material/SpecularProfile.h>
#include <Material/SubsurfaceProfile.generated.h>
#include <Material/SubsurfaceProfile.h>
#include <Material/ToonProfile.generated.h>
#include <Material/ToonProfile.h>
#include <MaterialSchema/ToonProfileDefaults.h>
#include <Object/ConstructionContext.h>
#include <TestSupport/Test.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>
#include <WorldIntegration/Materials/MaterialProfileTable.h>

// 렌더 머티리얼 profile 표 시험이다(Docs/Design/Renderer 32.6.12절 RS9b1b4a, ToonShading 5절,
// LayeredSurface 12.3절 — MaterialRenderCache가 쓰는 칸·override 풀기).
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
constexpr uint64 ToonAId = 0x9a7;
constexpr uint64 ToonBId = 0x9a8;
constexpr uint64 SpecularAId = 0x9a9;
constexpr uint64 SpecularBId = 0x9aa;
// profile마다 다른 평균 자유 경로 거리다(값 복사 확인).
constexpr float ProfileADistance = 0.25f;
constexpr float ProfileBDistance = 0.75f;
// toon profile마다 다른 그림자 소멸 계수다.
constexpr float ToonAExtinction = 3.0f;
constexpr float ToonBExtinction = 7.0f;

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

        const MaterialProfileHandles handles{owner.subsurfaceProfiles.View(),
                                             owner.toonProfiles.View(),
                                             owner.specularProfiles.View()};
        return BuildMaterialProfileTable(source, access, handles, material, out);
    }

    // 루트에 toon profile 칸 A·B를, override 인스턴스에 B override를 더한다. A는 ramp가 비어 있고
    // 확산 offset texture가 있다. B는 확산 ramp의 r과 간접 반사 ramp에 키가 있다.
    bool MakeToon() noexcept {
        ObjectRegistry& source = *env.source;
        const ObjectAccessContext access = source.OwnerAccess();
        toonA = MakeProfileAsset<ToonProfile>(env, ToonAId, packages[7]);
        toonB = MakeProfileAsset<ToonProfile>(env, ToonBId, packages[8]);
        return !toonA.IsNull() && !toonB.IsNull() &&
               asset_test::WithBorrow<ToonProfile>(
                   source, toonA,
                   [&](ToonProfile& value) noexcept {
                       value.shadowExtinction = ToonAExtinction;
                       return source
                           .SetReference(access, toonA, value.diffuseRampOffsetTexture, texture)
                           .IsOk();
                   }) &&
               asset_test::WithBorrow<ToonProfile>(
                   source, toonB,
                   [](ToonProfile& value) noexcept {
                       value.shadowExtinction = ToonBExtinction;
                       value.diffuseRampIncludesShadow = true;
                       return value.diffuseRamp.r.TryAddKey(0.0f, 0.5f).IsOk() &&
                              value.specularIndirectRamp.curve.TryAddKey(0.0f, 1.0f).IsOk() &&
                              value.specularIndirectRamp.curve.TryAddKey(1.0f, 0.0f).IsOk();
                   }) &&
               asset_test::WithBorrow<Material>(
                   source, root,
                   [&](Material& value) noexcept {
                       return source.AddReference(access, root, value.toonProfiles, toonA).IsOk() &&
                              source.AddReference(access, root, value.toonProfiles, toonB).IsOk();
                   }) &&
               asset_test::WithBorrow<MaterialInstance>(
                   source, overrideInstance, [&](MaterialInstance& value) noexcept {
                       value.overrideToonProfile = true;
                       return source
                           .SetReference(access, overrideInstance, value.toonProfileOverride, toonB)
                           .IsOk();
                   });
    }

    // 루트에 specular profile 칸 A·B를, override 인스턴스에 B override를 더한다. A는 곡선이 비어
    // 있고 텍스처가 있다. B는 HalfVector이고 보는 쪽 곡선의 r에만 키가 있다.
    bool MakeSpecular() noexcept {
        ObjectRegistry& source = *env.source;
        const ObjectAccessContext access = source.OwnerAccess();
        specularA = MakeProfileAsset<SpecularProfile>(env, SpecularAId, packages[9]);
        specularB = MakeProfileAsset<SpecularProfile>(env, SpecularBId, packages[10]);
        return !specularA.IsNull() && !specularB.IsNull() &&
               asset_test::WithBorrow<SpecularProfile>(
                   source, specularA,
                   [&](SpecularProfile& value) noexcept {
                       return source.SetReference(access, specularA, value.texture, texture).IsOk();
                   }) &&
               asset_test::WithBorrow<SpecularProfile>(
                   source, specularB,
                   [](SpecularProfile& value) noexcept {
                       value.format = SpecularProfileFormat::HalfVector;
                       return value.viewColor.r.TryAddKey(0.0f, 0.0f).IsOk() &&
                              value.viewColor.r.TryAddKey(1.0f, 1.0f).IsOk();
                   }) &&
               asset_test::WithBorrow<Material>(
                   source, root,
                   [&](Material& value) noexcept {
                       return source.AddReference(access, root, value.specularProfiles, specularA)
                                  .IsOk() &&
                              source.AddReference(access, root, value.specularProfiles, specularB)
                                  .IsOk();
                   }) &&
               asset_test::WithBorrow<MaterialInstance>(
                   source, overrideInstance, [&](MaterialInstance& value) noexcept {
                       value.overrideSpecularProfile = true;
                       return source
                           .SetReference(access, overrideInstance, value.specularProfileOverride,
                                         specularB)
                           .IsOk();
                   });
    }

    asset_test::AssetEnv& env;
    SystemAllocator allocator;
    RootRef<Object> packages[11];
    ObjectHandle root;
    ObjectHandle overrideInstance;
    ObjectHandle inheritInstance;
    ObjectHandle clearInstance;
    ObjectHandle profileA;
    ObjectHandle profileB;
    ObjectHandle texture;
    ObjectHandle toonA;
    ObjectHandle toonB;
    ObjectHandle specularA;
    ObjectHandle specularB;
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
    MaterialProfileHandles handles;
    handles.subsurfaceProfiles = nullSlot;
    auto missing =
        BuildMaterialProfileTable(source, access, handles, scene.overrideInstance, table);
    REQUIRE(!missing);
    CHECK(missing.Error() == ErrorCode::NotFound);
    CHECK(table.assets.IsEmpty() && table.settings.IsEmpty() && table.overrideProfile.IsNull());

    const ObjectHandle wrongType[1] = {scene.texture};
    handles.subsurfaceProfiles = wrongType;
    auto wrong = BuildMaterialProfileTable(source, access, handles, scene.root, table);
    CHECK(!wrong);
    CHECK(table.assets.IsEmpty());

    // 칸이 없는 머티리얼도 override는 푼다(override 인스턴스).
    auto empty = BuildMaterialProfileTable(source, access, MaterialProfileHandles{},
                                           scene.overrideInstance, table);
    REQUIRE(empty);
    CHECK(table.assets.IsEmpty());
    CHECK(table.overrideProfile == asset_test::FixedId(ProfileBId));
}

// toon profile도 칸 순서·override 상속이 같다. 키가 없는 ramp는 기본 ramp이고, 색 ramp에 키가
// 하나라도 있으면 커브 값(키가 없는 채널은 0)을 쓴다. 텍스처는 에셋 id로만 남는다(렌더 텍스처는
// 캐시가 채운다).
TEST(WorldIntegration_MaterialProfileTableToonProfiles) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready());
    REQUIRE(RegisterMaterialTypes(env.modules));
    ProfileScene scene(env);
    REQUIRE(scene.Make() && scene.MakeToon());
    MaterialProfileTable table(scene.allocator);

    REQUIRE(scene.Build(scene.root, table));
    REQUIRE(table.toonAssets.Size() == 2 && table.toonProfiles.Size() == 2);
    CHECK(table.toonAssets[0] == asset_test::FixedId(ToonAId));
    CHECK(table.toonAssets[1] == asset_test::FixedId(ToonBId));
    CHECK(table.toonOverride.IsNull() && !table.toonOverrideProfile);
    REQUIRE(table.toonProfiles[0] && table.toonProfiles[1]);
    const ToonProfileRenderData& a = *table.toonProfiles[0];
    const ToonProfileRenderData& b = *table.toonProfiles[1];
    CHECK(a.settings.shadowExtinction == ToonAExtinction);
    CHECK(!a.settings.diffuseRampIncludesShadow);
    CHECK(b.settings.shadowExtinction == ToonBExtinction);
    CHECK(b.settings.diffuseRampIncludesShadow);
    CHECK(a.patternAssets[0] == asset_test::FixedId(TextureId));
    CHECK(a.patternAssets[1].IsNull() && a.patternAssets[2].IsNull());
    CHECK(a.patterns[0].texture.IsNull());
    CHECK(b.patternAssets[0].IsNull());

    constexpr uint32 Samples = render::RenderToonRampSamples;
    constexpr float Tolerance = 1.0e-5f;
    bool defaults = true;
    bool keyed = true;
    for (uint32 index = 0; index < Samples; ++index) {
        const float position = static_cast<float>(index) / static_cast<float>(Samples - 1);
        const float diffuse =
            material::EvaluateToonRampKeys(material::ToonDefaultDiffuseRamp(), position);
        const float specular =
            material::EvaluateToonRampKeys(material::ToonDefaultSpecularRamp(), position);
        const render::RenderToonRampSample& first = a.ramp[index];
        defaults = defaults && first.diffuse[0] == diffuse && first.diffuse[2] == diffuse &&
                   first.specular[0] == specular && first.specular[2] == specular &&
                   math::Abs(first.hatching - position) <= Tolerance &&
                   math::Abs(first.specularIndirect - position) <= Tolerance;
        const render::RenderToonRampSample& second = b.ramp[index];
        keyed = keyed && second.diffuse[0] == 0.5f && second.diffuse[1] == 0.0f &&
                second.diffuse[2] == 0.0f && second.specular[1] == specular &&
                math::Abs(second.specularIndirect - (1.0f - position)) <= Tolerance;
    }

    CHECK(defaults);
    CHECK(keyed);

    REQUIRE(scene.Build(scene.overrideInstance, table));
    CHECK(table.toonAssets.Size() == 2);
    CHECK(table.toonOverride == asset_test::FixedId(ToonBId));
    REQUIRE(table.toonOverrideProfile);
    CHECK(table.toonOverrideProfile->settings.shadowExtinction == ToonBExtinction);
    // subsurface override를 끊은 손자도 toon override는 물려받는다(둘은 따로 푼다).
    REQUIRE(scene.Build(scene.clearInstance, table));
    CHECK(table.overrideProfile.IsNull());
    CHECK(table.toonOverride == asset_test::FixedId(ToonBId));

    // null 칸은 NotFound이고 앞서 채운 표를 지운다.
    ObjectRegistry& source = *env.source;
    const ObjectHandle nullSlot[2] = {scene.toonA, ObjectHandle{}};
    MaterialProfileHandles handles;
    handles.toonProfiles = nullSlot;
    auto missing = BuildMaterialProfileTable(source, source.OwnerAccess(), handles,
                                             scene.overrideInstance, table);
    REQUIRE(!missing);
    CHECK(missing.Error() == ErrorCode::NotFound);
    CHECK(table.toonAssets.IsEmpty() && table.toonProfiles.IsEmpty());
    CHECK(table.toonOverride.IsNull() && !table.toonOverrideProfile);
}

// specular profile도 같은 규칙이다. 키가 없는 곡선은 흰색이고, 키가 하나라도 있으면 커브 값(키가
// 없는 채널은 0)을 쓴다.
TEST(WorldIntegration_MaterialProfileTableSpecularProfiles) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready());
    REQUIRE(RegisterMaterialTypes(env.modules));
    ProfileScene scene(env);
    REQUIRE(scene.Make() && scene.MakeSpecular());
    MaterialProfileTable table(scene.allocator);

    REQUIRE(scene.Build(scene.root, table));
    REQUIRE(table.specularAssets.Size() == 2 && table.specularProfiles.Size() == 2);
    CHECK(table.specularAssets[0] == asset_test::FixedId(SpecularAId));
    CHECK(table.specularAssets[1] == asset_test::FixedId(SpecularBId));
    CHECK(table.specularOverride.IsNull() && !table.specularOverrideProfile);
    REQUIRE(table.specularProfiles[0] && table.specularProfiles[1]);
    const SpecularProfileRenderData& a = *table.specularProfiles[0];
    const SpecularProfileRenderData& b = *table.specularProfiles[1];
    CHECK(!a.halfVector && b.halfVector);
    CHECK(a.textureAsset == asset_test::FixedId(TextureId));
    CHECK(a.texture.texture.IsNull());
    CHECK(b.textureAsset.IsNull());

    constexpr uint32 Samples = render::RenderSpecularProfileSamples;
    constexpr float Tolerance = 1.0e-5f;
    const render::RenderSpecularProfileSample white;
    bool defaults = true;
    bool keyed = true;
    for (uint32 index = 0; index < Samples; ++index) {
        const float position = static_cast<float>(index) / static_cast<float>(Samples - 1);
        const render::RenderSpecularProfileSample& sample = b.curves[index];
        defaults = defaults && a.curves[index] == white;
        keyed = keyed && math::Abs(sample.view[0] - position) <= Tolerance &&
                sample.view[1] == 0.0f && sample.light[0] == 1.0f && sample.light[2] == 1.0f;
    }

    CHECK(defaults);
    CHECK(keyed);

    REQUIRE(scene.Build(scene.overrideInstance, table));
    CHECK(table.specularAssets.Size() == 2);
    CHECK(table.specularOverride == asset_test::FixedId(SpecularBId));
    REQUIRE(table.specularOverrideProfile);
    CHECK(table.specularOverrideProfile->halfVector);

    // null 칸은 NotFound이고 앞서 채운 표를 지운다.
    ObjectRegistry& source = *env.source;
    const ObjectHandle nullSlot[2] = {scene.specularA, ObjectHandle{}};
    MaterialProfileHandles handles;
    handles.specularProfiles = nullSlot;
    auto missing = BuildMaterialProfileTable(source, source.OwnerAccess(), handles,
                                             scene.overrideInstance, table);
    REQUIRE(!missing);
    CHECK(missing.Error() == ErrorCode::NotFound);
    CHECK(table.specularAssets.IsEmpty() && table.specularProfiles.IsEmpty());
    CHECK(table.specularOverride.IsNull() && !table.specularOverrideProfile);
}

} // namespace material_profile_table_tests_file
