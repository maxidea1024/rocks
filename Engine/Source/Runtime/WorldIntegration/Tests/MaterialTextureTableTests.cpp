#include <AssetRuntime/Tests/AssetTestSupport.h>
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

bool AddTextureParameter(Material& value, Guid id, uint32 texture) noexcept {
    material::MaterialParameterInfo info(value.parameters.GetAllocator());
    SetKey(info.key, id);
    info.type = material::MaterialParameterType::Texture;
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

    Array<ObjectHandle> base(allocator);
    Array<ObjectHandle> collections(allocator);
    return ResolveMaterialReferenceTables(source, access, resolved.Value().artifactOwner, base,
                                          collections)
               .IsOk() &&
           BuildMaterialTextureTable(source, access, base.View(), textures.View(), parameters,
                                     table)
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

} // namespace material_texture_table_tests_file
