#include <AssetRuntime/Tests/AssetTestSupport.h>
#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <Material/MaterialBase.generated.h>
#include <Material/MaterialInstance.generated.h>
#include <Material/MaterialInstance.h>
#include <Material/MaterialInstanceParameters.h>
#include <Material/MaterialModule.h>
#include <Material/MaterialReferenceTables.h>
#include <TestSupport/Test.h>
#include <Texture/SparseVolumeTexture.generated.h>
#include <Texture/SparseVolumeTexture.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>
#include <WorldIntegration/Materials/MaterialTextureTable.h>

// 렌더 머티리얼 텍스처 표 시험이다(Docs/Design/Renderer 23.7절 RS0b4b — parameter 단위 표).
using namespace rocks;

namespace material_texture_table_tests_file {

constexpr uint64 OwnerIdValue = 0x7b0;
// 두 Texture parameter(키 순)다. 둘 다 루트 기본 텍스처 하나(번호 0)를 쓴다.
constexpr Guid FirstTextureId{0x7b, 1};
constexpr Guid SecondTextureId{0x7b, 2};
// 두 SparseVolumeTexture parameter(키 순 — 텍스처 뒤)다. 둘 다 SVT 번호 0을 쓴다.
constexpr Guid FirstVolumeId{0x7b, 3};
constexpr Guid SecondVolumeId{0x7b, 4};

template <class T>
ObjectHandle MakeAsset(asset_test::AssetEnv& env, uint64 id, RootRef<Package>& package) noexcept {
    ObjectRegistry& source = *env.source;
    auto made =
        NewPackage(source, source.OwnerAccess(), asset_test::FixedId(id), PackageKind::Editor);
    if (!made) {
        return ObjectHandle{};
    }

    package = Move(made.Value());
    return asset_test::Make<T>(source, GeneratedType<T>::Id(), package.Handle(), "");
}

void SetKey(material::ParameterKey& key, Guid id) noexcept {
    key.ownerAssetId = asset_test::FixedId(OwnerIdValue);
    key.parameterId = id;
}

bool AddTextureParameter(
    Material& value, Guid id, uint32 texture,
    material::MaterialParameterType type = material::MaterialParameterType::Texture) noexcept {
    material::MaterialParameterInfo info(value.parameters.GetAllocator());
    SetKey(info.key, id);
    info.type = type;
    info.texture = texture;
    return value.parameters.TryPushBack(Move(info)).IsOk();
}

// instance(부모 root)가 첫 Texture parameter를 texture로 바꾼다.
bool OverrideFirst(ObjectRegistry& source, ObjectHandle instance, ObjectHandle root,
                   ObjectHandle texture) noexcept {
    const ObjectAccessContext access = source.OwnerAccess();
    return asset_test::WithBorrow<MaterialInstance>(
        source, instance, [&](MaterialInstance& value) noexcept {
            if (!source.SetReference(access, instance, value.parent, root)) {
                return false;
            }

            auto index = source.AddElement(access, instance, value.textureOverrides);
            if (!index) {
                return false;
            }

            SetKey(value.textureOverrides[index.Value()].key, FirstTextureId);
            return source
                .SetElementReference(access, instance, value.textureOverrides, index.Value(),
                                     value.textureOverrides[index.Value()].value, texture)
                .IsOk();
        });
}

// material을 풀고(인스턴스 사슬·artifact 주인의 번호 공간 — MS7a 5항) 표를 만든다.
// parameters·table을 채운다.
bool Build(ObjectRegistry& source, ObjectHandle material,
           Array<material::MaterialParameterInfo>& parameters, Array<ObjectHandle>& table,
           Allocator& allocator) noexcept {
    const ObjectAccessContext access = source.OwnerAccess();
    Array<ObjectHandle> textures(allocator);
    auto resolved =
        ResolveMaterialInstanceParameters(source, access, material, parameters, textures);
    if (!resolved) {
        return false;
    }

    MaterialReferenceTables owner(allocator);
    return ResolveMaterialReferenceTables(source, access, resolved.Value().artifactOwner, owner)
               .IsOk() &&
           BuildMaterialTextureTable(source, access, owner.textures.View(), textures.View(),
                                     parameters, table)
               .IsOk();
}

// 루트는 표가 referencedTextures 그대로다. 한 parameter만 override한 인스턴스는 그 텍스처를
// 덧붙이고 그 parameter만 새 번호다(다른 parameter는 루트 텍스처 그대로 — 같은 자리를 나눠 쓴다).
// 종류가 다른 override(Cube)는 거부되어 루트 텍스처다.
TEST(WorldIntegration_MaterialTextureTableIsPerParameter) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready());
    REQUIRE(RegisterMaterialTypes(env.modules));
    ObjectRegistry& source = *env.source;
    const ObjectAccessContext access = source.OwnerAccess();
    RootRef<Package> packages[6];
    const ObjectHandle root = MakeAsset<Material>(env, 0x7c0, packages[0]);
    const ObjectHandle instance = MakeAsset<MaterialInstance>(env, 0x7c1, packages[1]);
    const ObjectHandle wrongKind = MakeAsset<MaterialInstance>(env, 0x7c2, packages[2]);
    const ObjectHandle rootTexture = MakeAsset<Texture2D>(env, 0x7c3, packages[3]);
    const ObjectHandle overrideTexture = MakeAsset<Texture2D>(env, 0x7c4, packages[4]);
    const ObjectHandle cube = MakeAsset<TextureCube>(env, 0x7c5, packages[5]);
    REQUIRE(!root.IsNull() && !instance.IsNull() && !wrongKind.IsNull() && !rootTexture.IsNull() &&
            !overrideTexture.IsNull() && !cube.IsNull());
    REQUIRE(asset_test::WithBorrow<Material>(source, root, [&](Material& value) noexcept {
        return source.AddReference(access, root, value.referencedTextures, rootTexture).IsOk() &&
               AddTextureParameter(value, FirstTextureId, 0) &&
               AddTextureParameter(value, SecondTextureId, 0);
    }));
    REQUIRE(OverrideFirst(source, instance, root, overrideTexture));
    REQUIRE(OverrideFirst(source, wrongKind, root, cube));

    SystemAllocator allocator;
    Array<material::MaterialParameterInfo> parameters(allocator);
    Array<ObjectHandle> table(allocator);
    REQUIRE(Build(source, root, parameters, table, allocator));
    REQUIRE(table.Size() == 1 && parameters.Size() == 2);
    CHECK(table[0] == rootTexture);
    CHECK(parameters[0].texture == 0 && parameters[1].texture == 0);

    REQUIRE(Build(source, instance, parameters, table, allocator));
    REQUIRE(table.Size() == 2);
    CHECK(table[0] == rootTexture && table[1] == overrideTexture);
    CHECK(parameters[0].texture == 1);
    CHECK(parameters[1].texture == 0);

    REQUIRE(Build(source, wrongKind, parameters, table, allocator));
    REQUIRE(table.Size() == 1);
    CHECK(parameters[0].texture == 0 && parameters[1].texture == 0);
}

// sparse volume texture 표(MaterialSystem 6.14절 8항): 번호 공간이 텍스처와 따로다. 한 SVT
// parameter를 override하면 그 SVT를 SVT 표 뒤에 붙이고 그 parameter만 새 번호다. 텍스처
// parameter와 텍스처 표는 바뀌지 않는다.
TEST(WorldIntegration_MaterialSparseVolumeTextureTable) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready());
    REQUIRE(RegisterMaterialTypes(env.modules));
    ObjectRegistry& source = *env.source;
    const ObjectAccessContext access = source.OwnerAccess();
    RootRef<Package> packages[5];
    const ObjectHandle root = MakeAsset<Material>(env, 0x7d0, packages[0]);
    const ObjectHandle instance = MakeAsset<MaterialInstance>(env, 0x7d1, packages[1]);
    const ObjectHandle texture = MakeAsset<Texture2D>(env, 0x7d2, packages[2]);
    const ObjectHandle rootVolume = MakeAsset<StaticSparseVolumeTexture>(env, 0x7d3, packages[3]);
    const ObjectHandle overrideVolume =
        MakeAsset<AnimatedSparseVolumeTexture>(env, 0x7d4, packages[4]);
    REQUIRE(!root.IsNull() && !instance.IsNull() && !texture.IsNull() && !rootVolume.IsNull() &&
            !overrideVolume.IsNull());
    constexpr auto Volume = material::MaterialParameterType::SparseVolumeTexture;
    REQUIRE(asset_test::WithBorrow<Material>(source, root, [&](Material& value) noexcept {
        return source.AddReference(access, root, value.referencedTextures, texture).IsOk() &&
               source.AddReference(access, root, value.referencedSparseVolumeTextures, rootVolume)
                   .IsOk() &&
               AddTextureParameter(value, FirstTextureId, 0) &&
               AddTextureParameter(value, FirstVolumeId, 0, Volume) &&
               AddTextureParameter(value, SecondVolumeId, 0, Volume);
    }));
    REQUIRE(asset_test::WithBorrow<MaterialInstance>(
        source, instance, [&](MaterialInstance& value) noexcept {
            auto& overrides = value.sparseVolumeTextureOverrides;
            if (!source.SetReference(access, instance, value.parent, root)) {
                return false;
            }

            auto index = source.AddElement(access, instance, overrides);
            if (!index) {
                return false;
            }

            SetKey(overrides[index.Value()].key, SecondVolumeId);
            return source
                .SetElementReference(access, instance, overrides, index.Value(),
                                     overrides[index.Value()].value, overrideVolume)
                .IsOk();
        }));

    SystemAllocator allocator;
    for (ObjectHandle material : {root, instance}) {
        Array<material::MaterialParameterInfo> parameters(allocator);
        Array<ObjectHandle> chosen(allocator);
        auto resolved =
            ResolveMaterialInstanceParameters(source, access, material, parameters, chosen);
        REQUIRE(resolved);
        MaterialReferenceTables owner(allocator);
        REQUIRE(
            ResolveMaterialReferenceTables(source, access, resolved.Value().artifactOwner, owner));
        Array<ObjectHandle> textures(allocator);
        REQUIRE(BuildMaterialTextureTable(source, access, owner.textures.View(), chosen.View(),
                                          parameters, textures));
        Array<ObjectHandle> volumes(allocator);
        REQUIRE(BuildMaterialSparseVolumeTextureTable(owner.sparseVolumeTextures.View(),
                                                      chosen.View(), parameters, volumes));
        REQUIRE(parameters.Size() == 3);
        REQUIRE(textures.Size() == 1);
        CHECK(textures[0] == texture);
        CHECK(parameters[0].texture == 0 && parameters[1].texture == 0);
        const bool overridden = material == instance;
        REQUIRE(volumes.Size() == (overridden ? 2u : 1u));
        CHECK(volumes[0] == rootVolume);
        CHECK(parameters[2].texture == (overridden ? 1u : 0u));
        CHECK(!overridden || volumes[1] == overrideVolume);
    }
}

// 런타임 가상 텍스처 표(VirtualTexture 7.7절): 번호 공간이 텍스처와 따로이고, override한
// parameter만 표 뒤의 새 번호를 가리킨다.
TEST(WorldIntegration_MaterialVirtualTextureTable) {
    SystemAllocator allocator;
    const ObjectHandle base[] = {ObjectHandle{1, 1, 1}, ObjectHandle{1, 2, 1}};
    const ObjectHandle texture{1, 3, 1};
    const ObjectHandle chosen{1, 4, 1};
    constexpr auto Ground = material::MaterialParameterType::RuntimeVirtualTexture;
    struct Row {
        material::MaterialParameterType type;
        uint32 reference;
        ObjectHandle value;
        uint32 expected;
    };

    const Row rows[] = {
        // 텍스처 parameter는 번호가 표 안이어도 그대로다.
        {material::MaterialParameterType::Texture, 0, texture, 0},
        {Ground, 1, chosen, 2},
        // 바꾸지 않은 것, 기본값과 같은 것이다. 기본 에셋이 없는 것은 번역 때 상수가 되어 읽는 칸이
        // 없다.
        {Ground, 1, ObjectHandle{}, 1},
        {Ground, 0, base[0], 0},
        {Ground, material::NoMaterialReference, chosen, material::NoMaterialReference},
    };
    Array<material::MaterialParameterInfo> parameters(allocator);
    Array<ObjectHandle> values(allocator);
    for (const Row& row : rows) {
        REQUIRE(parameters.TryEmplaceBack(allocator));
        parameters.Last().type = row.type;
        parameters.Last().texture = row.reference;
        REQUIRE(values.TryPushBack(row.value));
    }

    Array<ObjectHandle> table(allocator);
    REQUIRE(BuildMaterialVirtualTextureTable(base, values.View(), parameters, table));
    REQUIRE(table.Size() == 3);
    CHECK(table[0] == base[0] && table[1] == base[1] && table[2] == chosen);
    for (usize index = 0; index < parameters.Size(); ++index) {
        CHECK(parameters[index].texture == rows[index].expected);
    }
}

} // namespace material_texture_table_tests_file
