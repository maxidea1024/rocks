#include <AssetRuntime/Tests/AssetTestSupport.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <Material/MaterialBase.generated.h>
#include <Material/MaterialInstance.generated.h>
#include <Material/MaterialInstance.h>
#include <Material/MaterialInstanceParameters.h>
#include <Material/MaterialModule.h>
#include <TestSupport/Test.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>

// 인스턴스 파라미터 해석 시험이다(Docs/Design/MaterialSystem 12.9절 MS6a): 루트 사본, 잎에 가까운
// override가 이김(Scalar·Vector·DoubleVector·DynamicBool·Texture), 종류가 다른 같은 키·아직
// 적용하지 않는 종류는 기본값, 루트 표에 없는 키는 무시, 오류(null·종류·부모 없음·순환·텍스처
// 번호).
using namespace rocks;
namespace material_instance_parameters_tests_file {

namespace {

constexpr uint64 OwnerIdValue = 0x6b0;
constexpr Guid ScalarId{0x6b, 1};
constexpr Guid VectorId{0x6b, 2};
constexpr Guid TextureId{0x6b, 3};
constexpr Guid FontId{0x6b, 4};
constexpr Guid DoubleId{0x6b, 5};
constexpr Guid DynamicId{0x6b, 6};
constexpr Guid MissingId{0x6b, 7};
constexpr double RootScalar = 0.5;
constexpr float MidScalar = 0.75f;
constexpr float LeafScalar = 0.875f;
constexpr double RootFont = 3.0;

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

bool AddParameter(Material& value, Guid id, material::MaterialParameterType type, double first,
                  uint32 texture = material::NoMaterialReference) noexcept {
    material::MaterialParameterInfo info(value.parameters.GetAllocator());
    SetKey(info.key, id);
    info.type = type;
    info.defaults[0] = first;
    info.texture = texture;
    return value.parameters.TryPushBack(Move(info)).IsOk();
}

} // namespace

TEST(MaterialInstance_ResolvesParameterChain) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready());
    REQUIRE(RegisterMaterialTypes(env.modules));
    ObjectRegistry& source = *env.source;
    const ObjectAccessContext access = source.OwnerAccess();
    RootRef<Package> packages[8];
    const ObjectHandle root = MakeAsset<Material>(env, 0x6c0, packages[0]);
    const ObjectHandle mid = MakeAsset<MaterialInstance>(env, 0x6c1, packages[1]);
    const ObjectHandle leaf = MakeAsset<MaterialInstance>(env, 0x6c2, packages[2]);
    const ObjectHandle rootTexture = MakeAsset<Texture2D>(env, 0x6c3, packages[3]);
    const ObjectHandle overrideTexture = MakeAsset<Texture2D>(env, 0x6c4, packages[4]);
    const ObjectHandle orphan = MakeAsset<MaterialInstance>(env, 0x6c5, packages[5]);
    const ObjectHandle loop = MakeAsset<MaterialInstance>(env, 0x6c6, packages[6]);
    const ObjectHandle dangling = MakeAsset<MaterialInstance>(env, 0x6c7, packages[7]);
    REQUIRE(!root.IsNull() && !mid.IsNull() && !leaf.IsNull() && !rootTexture.IsNull() &&
            !overrideTexture.IsNull() && !orphan.IsNull() && !loop.IsNull() && !dangling.IsNull());

    // 루트 표는 키 순(같은 소유자 — parameterId 순)이다.
    REQUIRE(asset_test::WithBorrow<Material>(source, root, [&](Material& value) noexcept {
        using material::MaterialParameterType;
        return source.AddReference(access, root, value.referencedTextures, rootTexture).IsOk() &&
               AddParameter(value, ScalarId, MaterialParameterType::Scalar, RootScalar) &&
               AddParameter(value, VectorId, MaterialParameterType::Vector, 0.0) &&
               AddParameter(value, TextureId, MaterialParameterType::Texture, 0.0, 0) &&
               AddParameter(value, FontId, MaterialParameterType::Font, RootFont) &&
               AddParameter(value, DoubleId, MaterialParameterType::DoubleVector, 0.0) &&
               AddParameter(value, DynamicId, MaterialParameterType::DynamicBool, 0.0);
    }));

    // 중간: Scalar·Texture·DoubleVector override, Scalar 키에 Vector 값(종류 다름 — 무시), 표에
    // 없는 키(무시), Font(아직 적용하지 않음).
    REQUIRE(asset_test::WithBorrow<MaterialInstance>(
        source, mid, [&](MaterialInstance& value) noexcept {
            material::ScalarParameterOverride scalar(value.scalarOverrides.GetAllocator());
            SetKey(scalar.key, ScalarId);
            scalar.value = MidScalar;
            material::ScalarParameterOverride missing(value.scalarOverrides.GetAllocator());
            SetKey(missing.key, MissingId);
            missing.value = 9.0f;
            material::VectorParameterOverride wrong(value.vectorOverrides.GetAllocator());
            SetKey(wrong.key, ScalarId);
            wrong.value.r = 7.0f;
            material::DoubleVectorParameterOverride wide(
                value.doubleVectorOverrides.GetAllocator());
            SetKey(wide.key, DoubleId);
            wide.x = 1.0;
            wide.w = 4.0;
            material::FontParameterOverride font(value.fontOverrides.GetAllocator());
            SetKey(font.key, FontId);
            if (!source.SetReference(access, mid, value.parent, root) ||
                !value.scalarOverrides.TryPushBack(Move(scalar)) ||
                !value.scalarOverrides.TryPushBack(Move(missing)) ||
                !value.vectorOverrides.TryPushBack(Move(wrong)) ||
                !value.doubleVectorOverrides.TryPushBack(Move(wide)) ||
                !value.fontOverrides.TryPushBack(Move(font))) {
                return false;
            }

            auto index = source.AddElement(access, mid, value.textureOverrides);
            if (!index) {
                return false;
            }

            SetKey(value.textureOverrides[index.Value()].key, TextureId);
            return source
                .SetElementReference(access, mid, value.textureOverrides, index.Value(),
                                     value.textureOverrides[index.Value()].value, overrideTexture)
                .IsOk();
        }));

    // 잎: Scalar(중간을 덮는다 — 같은 키 둘은 처음 것)·DynamicBool·Vector override, 값 없는
    // 텍스처 override(건너뛴다 — 중간 것이 남는다).
    REQUIRE(asset_test::WithBorrow<MaterialInstance>(
        source, leaf, [&](MaterialInstance& value) noexcept {
            material::ScalarParameterOverride scalar(value.scalarOverrides.GetAllocator());
            SetKey(scalar.key, ScalarId);
            scalar.value = LeafScalar;
            material::DynamicBoolParameterOverride flag(value.dynamicBoolOverrides.GetAllocator());
            SetKey(flag.key, DynamicId);
            flag.value = true;
            material::VectorParameterOverride color(value.vectorOverrides.GetAllocator());
            SetKey(color.key, VectorId);
            color.value.g = 0.25f;
            color.value.a = 1.0f;
            material::ScalarParameterOverride later(value.scalarOverrides.GetAllocator());
            SetKey(later.key, ScalarId);
            later.value = 0.125f;
            auto empty = source.AddElement(access, leaf, value.textureOverrides);
            if (!empty) {
                return false;
            }

            SetKey(value.textureOverrides[empty.Value()].key, TextureId);
            return source.SetReference(access, leaf, value.parent, mid).IsOk() &&
                   value.scalarOverrides.TryPushBack(Move(scalar)).IsOk() &&
                   value.scalarOverrides.TryPushBack(Move(later)).IsOk() &&
                   value.dynamicBoolOverrides.TryPushBack(Move(flag)).IsOk() &&
                   value.vectorOverrides.TryPushBack(Move(color)).IsOk();
        }));
    REQUIRE(asset_test::WithBorrow<MaterialInstance>(
        source, loop, [&](MaterialInstance& value) noexcept {
            return source.SetReference(access, loop, value.parent, loop).IsOk();
        }));
    REQUIRE(asset_test::WithBorrow<MaterialInstance>(
        source, dangling, [&](MaterialInstance& value) noexcept {
            return source.SetReference(access, dangling, value.parent, orphan).IsOk();
        }));

    Array<material::MaterialParameterInfo> parameters(env.allocator);
    Array<ObjectHandle> textures(env.allocator);
    const auto resolve = [&](ObjectHandle material) noexcept {
        return ResolveMaterialInstanceParameters(source, access, material, parameters, textures);
    };

    auto fromLeaf = resolve(leaf);
    REQUIRE(fromLeaf && fromLeaf.Value() == root);
    REQUIRE(parameters.Size() == 6 && textures.Size() == 6);
    CHECK(parameters[0].key.parameterId == ScalarId);
    CHECK(parameters[0].defaults[0] == static_cast<double>(LeafScalar));
    CHECK(parameters[1].defaults[1] == 0.25 && parameters[1].defaults[3] == 1.0);
    CHECK(textures[2] == overrideTexture);
    CHECK(parameters[3].defaults[0] == RootFont);
    CHECK(parameters[4].defaults[0] == 1.0 && parameters[4].defaults[3] == 4.0);
    CHECK(parameters[5].defaults[0] == 1.0);
    for (usize index = 0; index < textures.Size(); ++index) {
        CHECK(index == 2 || textures[index].IsNull());
    }

    auto fromMid = resolve(mid);
    REQUIRE(fromMid && fromMid.Value() == root);
    CHECK(parameters[0].defaults[0] == static_cast<double>(MidScalar));
    CHECK(parameters[1].defaults[1] == 0.0);
    CHECK(parameters[5].defaults[0] == 0.0);

    auto fromRoot = resolve(root);
    REQUIRE(fromRoot && fromRoot.Value() == root);
    CHECK(parameters[0].defaults[0] == RootScalar);
    CHECK(textures[2] == rootTexture);

    CHECK(resolve(ObjectHandle{}).Error() == ErrorCode::InvalidArgument);
    CHECK(resolve(rootTexture).Error() == ErrorCode::TypeMismatch);
    CHECK(resolve(orphan).Error() == ErrorCode::NotFound);
    CHECK(resolve(dangling).Error() == ErrorCode::NotFound);
    CHECK(resolve(loop).Error() == ErrorCode::CorruptData);

    // 루트 참조 텍스처 번호가 범위 밖이면 CorruptData다.
    REQUIRE(asset_test::WithBorrow<Material>(source, root, [&](Material& value) noexcept {
        value.parameters[2].texture = 5;
        return true;
    }));
    CHECK(resolve(leaf).Error() == ErrorCode::CorruptData);
}

} // namespace material_instance_parameters_tests_file
