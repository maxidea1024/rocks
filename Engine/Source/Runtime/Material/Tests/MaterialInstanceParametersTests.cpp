#include <AssetRuntime/Tests/AssetTestSupport.h>
#include <Base/InitializerList.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>
#include <Font/Font.generated.h>
#include <Font/Font.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <Material/MaterialBase.generated.h>
#include <Material/MaterialFontParameters.h>
#include <Material/MaterialInstance.generated.h>
#include <Material/MaterialInstance.h>
#include <Material/MaterialInstanceParameters.h>
#include <Material/MaterialModule.h>
#include <Material/MaterialPrerequisiteCheck.h>
#include <Material/MaterialReferenceTables.h>
#include <Material/MaterialSparseVolumeTextureParameter.h>
#include <Material/MaterialStaticPermutation.h>
#include <Material/SubsurfaceProfile.generated.h>
#include <Material/SubsurfaceProfile.h>
#include <PhysicsAssets/PhysicalMaterial.generated.h>
#include <PhysicsAssets/PhysicalMaterial.h>
#include <TestSupport/Test.h>
#include <Texture/SparseVolumeTexture.generated.h>
#include <Texture/SparseVolumeTexture.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>
#include <VirtualTextureTypes/RuntimeVirtualTexture.generated.h>
#include <VirtualTextureTypes/RuntimeVirtualTexture.h>

// 인스턴스 파라미터 해석 시험이다(Docs/Design/MaterialSystem 12.9절 MS6a·MS6b3): 루트 사본, 잎에
// 가까운 override가 이김(Scalar·Vector·DoubleVector·DynamicBool·Texture·글꼴), 종류가 다른 같은 키·
// 아직 적용하지 않는 종류는 기본값, 루트 표에 없는 키는 무시, 오류(null·종류·부모 없음·순환·텍스처
// 번호), 가장 가까운 static 변형이 artifact 주인이고 그 표가 사본이다. SVT 파라미터(6.14절 3항)는
// 같은 규칙으로 SVT 번호 공간을 쓰고 첫 SVT 파라미터 함수가 같은 값을 고른다.
using namespace rocks;
namespace material_instance_parameters_tests_file {

namespace {

// 시험 하나 동안 Material.Instance 범주의 Warning 이상 기록을 센다(이 범위 동안 Log가 여기로 간다).
struct InstanceWarnings {
    InstanceWarnings() noexcept : logs(logAllocator, Config()), installed(logs) {
        started = logs.Start().IsOk() && logs.AddSink(sink).IsOk();
    }

    static LogSystemConfig Config() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Warning;
        return config;
    }

    // 지금까지 센 수다(센 뒤 0으로 되돌린다).
    uint32 Take() noexcept {
        (void)logs.Pump();
        const uint32 count = sink.count;
        sink.count = 0;
        return count;
    }

    class Sink final : public RuntimeLogSink {
    public:
        Result<void> Write(const LogEvent& event) noexcept override {
            if (event.level >= LogLevel::Warning && event.category == "Material.Instance") {
                ++count;
            }

            return Result<void>::Success();
        }

        uint32 count = 0;
    };

    // sink는 logs보다 오래 산다(먼저 선언).
    Sink sink;
    SystemAllocator logAllocator;
    LogSystem logs;
    LogInstallScope installed;
    bool started = false;
};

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
    info.defaultOwner = info.key.ownerAssetId;
    info.type = type;
    info.defaults[0] = first;
    info.texture = texture;
    return value.parameters.TryPushBack(Move(info)).IsOk();
}

// 글꼴 파라미터다. 표에는 페이지 텍스처를 가리키는 Texture 종류로 적힌다(6.15절 5항).
bool AddFontParameter(Material& value, Guid id,
                      uint32 texture = material::NoMaterialReference) noexcept {
    if (!AddParameter(value, id, material::MaterialParameterType::Texture, RootFont, texture)) {
        return false;
    }

    value.parameters.Last().isFont = true;
    return true;
}

// owner(Material이 아닌 인스턴스)의 글꼴 override 끝에 하나를 더한다.
bool AddFontOverride(ObjectRegistry& registry, ObjectHandle owner, Guid id, ObjectHandle font,
                     int32 page) noexcept {
    const ObjectAccessContext access = registry.OwnerAccess();
    return asset_test::WithBorrow<MaterialInstance>(
        registry, owner, [&](MaterialInstance& value) noexcept {
            auto index = registry.AddElement(access, owner, value.fontOverrides);
            if (!index) {
                return false;
            }

            FontParameterOverride& item = value.fontOverrides[index.Value()];
            SetKey(item.key, id);
            item.page = page;
            return registry
                .SetElementReference(access, owner, value.fontOverrides, index.Value(), item.font,
                                     font)
                .IsOk();
        });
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
               AddFontParameter(value, FontId) &&
               AddParameter(value, DoubleId, MaterialParameterType::DoubleVector, 0.0) &&
               AddParameter(value, DynamicId, MaterialParameterType::DynamicBool, 0.0);
    }));

    // 중간: Scalar·Texture·DoubleVector override, Scalar 키에 Vector 값(종류 다름 — 무시), 표에
    // 없는 키(무시), 글꼴이 빈 글꼴 override(override가 아니다).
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
            if (!source.SetReference(access, mid, value.parent, root) ||
                !value.scalarOverrides.TryPushBack(Move(scalar)) ||
                !value.scalarOverrides.TryPushBack(Move(missing)) ||
                !value.vectorOverrides.TryPushBack(Move(wrong)) ||
                !value.doubleVectorOverrides.TryPushBack(Move(wide))) {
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

    REQUIRE(AddFontOverride(source, mid, FontId, ObjectHandle{}, 0));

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
    REQUIRE(fromLeaf && fromLeaf.Value().root == root && fromLeaf.Value().artifactOwner == root);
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

    // MS-T9: 파라미터 이름을 바꿔도 override는 키(parameterId)로 남는다.
    REQUIRE(asset_test::WithBorrow<Material>(source, root, [&](Material& value) noexcept {
        auto renamed = source.Names()->TryIntern("RenamedGloss");
        if (!renamed) {
            return false;
        }

        value.parameters[0].name = renamed.Value();
        return true;
    }));
    auto afterRename = resolve(leaf);
    REQUIRE(afterRename);
    CHECK(parameters[0].defaults[0] == static_cast<double>(LeafScalar));

    auto fromMid = resolve(mid);
    REQUIRE(fromMid && fromMid.Value().root == root);
    CHECK(parameters[0].defaults[0] == static_cast<double>(MidScalar));
    CHECK(parameters[1].defaults[1] == 0.0);
    CHECK(parameters[5].defaults[0] == 0.0);

    auto fromRoot = resolve(root);
    REQUIRE(fromRoot && fromRoot.Value().root == root && fromRoot.Value().artifactOwner == root);
    CHECK(parameters[0].defaults[0] == RootScalar);
    CHECK(textures[2] == rootTexture);

    // 저장하지 않은 기본값: 인스턴스가 덮지 않은 값만 바뀐다. 종류나 주인이 다르면 쓰지 않는다.
    const AssetId owner = asset_test::FixedId(OwnerIdValue);
    using material::MaterialParameterType;
    const MaterialDraftDefault drafts[] = {
        {.owner = owner,
         .parameterId = ScalarId,
         .type = MaterialParameterType::Scalar,
         .values = {0.25}},
        {.owner = owner,
         .parameterId = VectorId,
         .type = MaterialParameterType::Vector,
         .values = {0.1, 0.2, 0.3, 0.4}},
        {.owner = owner, .parameterId = DoubleId, .type = MaterialParameterType::Vector},
        {.owner = asset_test::FixedId(OwnerIdValue + 1),
         .parameterId = DynamicId,
         .type = MaterialParameterType::DynamicBool,
         .values = {1.0}},
        {.owner = owner,
         .parameterId = FontId,
         .type = MaterialParameterType::Font,
         .values = {7.0}}};
    const auto resolveDrafts = [&](ObjectHandle material) noexcept {
        return ResolveMaterialInstanceParameters(source, access, material, parameters, textures,
                                                 drafts)
            .IsOk();
    };
    REQUIRE(resolveDrafts(root));
    CHECK(parameters[0].defaults[0] == 0.25);
    CHECK(parameters[1].defaults[0] == 0.1 && parameters[1].defaults[3] == 0.4);
    CHECK(textures[2] == rootTexture && parameters[3].defaults[0] == RootFont);
    CHECK(parameters[4].defaults[0] == 0.0 && parameters[5].defaults[0] == 0.0);
    REQUIRE(resolveDrafts(mid));
    CHECK(parameters[0].defaults[0] == static_cast<double>(MidScalar));
    CHECK(parameters[1].defaults[2] == 0.3 && parameters[4].defaults[0] == 1.0);
    // 함수 인스턴스가 정한 기본값은 함수의 값이 아니다.
    REQUIRE(asset_test::WithBorrow<Material>(source, root, [&](Material& value) noexcept {
        value.parameters[0].defaultOwner = asset_test::FixedId(OwnerIdValue + 1);
        return true;
    }));
    REQUIRE(resolveDrafts(root));
    CHECK(parameters[0].defaults[0] == RootScalar && parameters[1].defaults[0] == 0.1);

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

// MS6b3: 잎 → 루트로 staticPermutation.artifacts가 있는 처음 인스턴스가 artifact 주인이고(변형이
// 둘이면 가까운 쪽, 표만 있고 artifact가 없으면 주인이 아니다), 사본 표는 그 변형의 표다(텍스처
// 번호는 루트 referencedTextures). 주인 아래·위 인스턴스의 override가 모두 적용되고 변형 표에 없는
// 키는 무시한다. 쿠킹 안 된 패키지에서 주인보다 잎 쪽 static override는 Warning이다(엔진 기본
// 머티리얼 루트의 trait는 제외).
TEST(MaterialInstance_ResolvesStaticPermutationOwner) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready());
    REQUIRE(RegisterMaterialTypes(env.modules));
    ObjectRegistry& source = *env.source;
    const ObjectAccessContext access = source.OwnerAccess();
    InstanceWarnings warnings;
    REQUIRE(warnings.started);
    RootRef<Package> packages[10];
    const ObjectHandle root = MakeAsset<Material>(env, 0x6d0, packages[0]);
    const ObjectHandle upper = MakeAsset<MaterialInstance>(env, 0x6d1, packages[1]);
    const ObjectHandle variant = MakeAsset<MaterialInstance>(env, 0x6d2, packages[2]);
    const ObjectHandle leaf = MakeAsset<MaterialInstance>(env, 0x6d3, packages[3]);
    const ObjectHandle rootTexture = MakeAsset<Texture2D>(env, 0x6d4, packages[4]);
    const ObjectHandle overrideTexture = MakeAsset<Texture2D>(env, 0x6d5, packages[5]);
    const ObjectHandle rootProfile = MakeAsset<SubsurfaceProfile>(env, 0x6d6, packages[6]);
    const ObjectHandle layerProfile = MakeAsset<SubsurfaceProfile>(env, 0x6d7, packages[7]);
    const ObjectHandle rootPhysical = MakeAsset<PhysicalMaterial>(env, 0x6d8, packages[8]);
    const ObjectHandle layerPhysical = MakeAsset<PhysicalMaterial>(env, 0x6d9, packages[9]);
    REQUIRE(!root.IsNull() && !upper.IsNull() && !variant.IsNull() && !leaf.IsNull() &&
            !rootTexture.IsNull() && !overrideTexture.IsNull() && !rootProfile.IsNull() &&
            !layerProfile.IsNull() && !rootPhysical.IsNull() && !layerPhysical.IsNull());

    REQUIRE(asset_test::WithBorrow<Material>(source, root, [&](Material& value) noexcept {
        using material::MaterialParameterType;
        return source.AddReference(access, root, value.referencedTextures, rootTexture).IsOk() &&
               AddParameter(value, ScalarId, MaterialParameterType::Scalar, RootScalar) &&
               AddParameter(value, VectorId, MaterialParameterType::Vector, 0.0) &&
               AddParameter(value, TextureId, MaterialParameterType::Texture, 0.0, 0);
    }));
    // upper: 루트 아래 override(주인 위 — 적용된다).
    REQUIRE(asset_test::WithBorrow<MaterialInstance>(
        source, upper, [&](MaterialInstance& value) noexcept {
            material::ScalarParameterOverride scalar(value.scalarOverrides.GetAllocator());
            SetKey(scalar.key, ScalarId);
            scalar.value = MidScalar;
            return source.SetReference(access, upper, value.parent, root).IsOk() &&
                   value.scalarOverrides.TryPushBack(Move(scalar)).IsOk();
        }));
    // variant: 자기 표(Scalar·Texture — Vector는 변형이 닿지 않는다)와 artifact 하나.
    const auto fillPermutation = [&](ObjectHandle owner, uint32 texture, bool artifact) noexcept {
        return asset_test::WithBorrow<MaterialInstance>(
            source, owner, [&](MaterialInstance& value) noexcept {
                MaterialStaticPermutation& permutation = value.staticPermutation;
                permutation.parameters.Clear();
                permutation.artifacts.Clear();
                const Guid ids[] = {ScalarId, TextureId};
                for (const Guid id : ids) {
                    material::MaterialParameterInfo info(permutation.parameters.GetAllocator());
                    SetKey(info.key, id);
                    info.type = id == ScalarId ? material::MaterialParameterType::Scalar
                                               : material::MaterialParameterType::Texture;
                    info.texture = id == ScalarId ? material::NoMaterialReference : texture;
                    if (!permutation.parameters.TryPushBack(Move(info))) {
                        return false;
                    }
                }

                if (!artifact) {
                    return true;
                }

                material::MaterialArtifact made(permutation.artifacts.GetAllocator());
                return permutation.artifacts.TryPushBack(Move(made)).IsOk();
            });
    };
    REQUIRE(fillPermutation(variant, 0, true));
    REQUIRE(asset_test::WithBorrow<MaterialInstance>(
        source, variant, [&](MaterialInstance& value) noexcept {
            material::StaticSwitchOverride flag(value.staticSwitchOverrides.GetAllocator());
            return source.SetReference(access, variant, value.parent, upper).IsOk() &&
                   value.staticSwitchOverrides.TryPushBack(Move(flag)).IsOk();
        }));
    // leaf: 주인 아래 Scalar·Vector·Texture override(Vector는 변형 표에 없어 무시).
    REQUIRE(asset_test::WithBorrow<MaterialInstance>(
        source, leaf, [&](MaterialInstance& value) noexcept {
            material::ScalarParameterOverride scalar(value.scalarOverrides.GetAllocator());
            SetKey(scalar.key, ScalarId);
            scalar.value = LeafScalar;
            material::VectorParameterOverride color(value.vectorOverrides.GetAllocator());
            SetKey(color.key, VectorId);
            color.value.r = 1.0f;
            if (!source.SetReference(access, leaf, value.parent, variant) ||
                !value.scalarOverrides.TryPushBack(Move(scalar)) ||
                !value.vectorOverrides.TryPushBack(Move(color))) {
                return false;
            }

            auto index = source.AddElement(access, leaf, value.textureOverrides);
            if (!index) {
                return false;
            }

            SetKey(value.textureOverrides[index.Value()].key, TextureId);
            return source
                .SetElementReference(access, leaf, value.textureOverrides, index.Value(),
                                     value.textureOverrides[index.Value()].value, overrideTexture)
                .IsOk();
        }));

    Array<material::MaterialParameterInfo> parameters(env.allocator);
    Array<ObjectHandle> textures(env.allocator);
    const auto resolve = [&](ObjectHandle material) noexcept {
        return ResolveMaterialInstanceParameters(source, access, material, parameters, textures);
    };

    auto fromLeaf = resolve(leaf);
    REQUIRE(fromLeaf);
    CHECK(fromLeaf.Value().root == root);
    CHECK(fromLeaf.Value().artifactOwner == variant);
    REQUIRE(parameters.Size() == 2 && textures.Size() == 2);
    CHECK(parameters[0].key.parameterId == ScalarId);
    CHECK(parameters[0].defaults[0] == static_cast<double>(LeafScalar));
    CHECK(parameters[1].key.parameterId == TextureId);
    CHECK(textures[0].IsNull());
    CHECK(textures[1] == overrideTexture);
    // 주인 자신의 static override는 경고하지 않는다.
    CHECK(warnings.Take() == 0);

    auto fromVariant = resolve(variant);
    REQUIRE(fromVariant && fromVariant.Value().artifactOwner == variant);
    CHECK(parameters[0].defaults[0] == static_cast<double>(MidScalar));
    CHECK(textures[1] == rootTexture);

    auto fromUpper = resolve(upper);
    REQUIRE(fromUpper && fromUpper.Value().artifactOwner == root);
    REQUIRE(parameters.Size() == 3);
    CHECK(parameters[0].defaults[0] == static_cast<double>(MidScalar));

    // 변형이 둘이면 잎에 가까운 쪽이 주인이다.
    REQUIRE(fillPermutation(upper, 0, true));
    auto twoVariants = resolve(leaf);
    REQUIRE(twoVariants && twoVariants.Value().artifactOwner == variant);
    auto fromUpperVariant = resolve(upper);
    REQUIRE(fromUpperVariant && fromUpperVariant.Value().artifactOwner == upper);
    // artifact 없이 표만 있는 인스턴스는 주인이 아니다(위 변형으로 간다).
    REQUIRE(fillPermutation(variant, 0, false));
    auto tableOnly = resolve(leaf);
    REQUIRE(tableOnly && tableOnly.Value().artifactOwner == upper);
    // 주인(upper)보다 잎 쪽의 static override(variant의 스위치)는 쿠킹 안 된 패키지라 Warning이다.
    CHECK(warnings.Take() == 1);

    // 엔진 기본 머티리얼 루트에서도 trait만 덮은 인스턴스는 변형이라 경고한다(쿠킹 판정·색인
    // 태그와 같은 규칙 — 12.11절 MS7c).
    REQUIRE(asset_test::WithBorrow<MaterialInstance>(
        source, leaf, [](MaterialInstance& value) noexcept {
            value.traitOverrides.blendMode = BlendMode::Masked;
            return true;
        }));
    REQUIRE(fillPermutation(variant, 0, true));
    REQUIRE(resolve(leaf));
    CHECK(warnings.Take() == 1);
    REQUIRE(asset_test::WithBorrow<Material>(source, root, [](Material& value) noexcept {
        value.traits.engineDefaultMaterial = true;
        return true;
    }));
    REQUIRE(resolve(leaf));
    CHECK(warnings.Take() == 1);

    // MS7a2: 번호가 루트 표 크기 이상이면 주인 사슬의 layerTextures다(루트 표 ++ 레이어 표).
    REQUIRE(fillPermutation(variant, 1, true));
    REQUIRE(asset_test::WithBorrow<MaterialInstance>(
        source, variant, [&](MaterialInstance& value) noexcept {
            return source.AddReference(access, variant, value.layerTextures, overrideTexture)
                .IsOk();
        }));
    auto layered = resolve(variant);
    REQUIRE(layered && layered.Value().artifactOwner == variant);
    CHECK(textures[1] == overrideTexture);
    MaterialReferenceTables tables(env.allocator);
    REQUIRE(ResolveMaterialReferenceTables(source, access, leaf, tables));
    const Array<ObjectHandle>& tableTextures = tables.textures;
    REQUIRE(tableTextures.Size() == 2);
    CHECK(tableTextures[0] == rootTexture);
    CHECK(tableTextures[1] == overrideTexture);

    // profile 번호 공간도 같은 규칙이다(루트 subsurfaceProfiles ++ 사슬의 layerSubsurfaceProfiles
    // — Renderer 32.6.5절): 레이어 override 인스턴스의 새 profile은 루트 표 뒤 번호다.
    REQUIRE(asset_test::WithBorrow<Material>(source, root, [&](Material& value) noexcept {
        return source.AddReference(access, root, value.subsurfaceProfiles, rootProfile).IsOk() &&
               source.AddReference(access, root, value.referencedPhysicalMaterials, rootPhysical)
                   .IsOk();
    }));
    REQUIRE(asset_test::WithBorrow<MaterialInstance>(
        source, variant, [&](MaterialInstance& value) noexcept {
            return source.AddReference(access, variant, value.layerSubsurfaceProfiles, layerProfile)
                       .IsOk() &&
                   source.AddReference(access, variant, value.layerPhysicalMaterials, layerPhysical)
                       .IsOk();
        }));
    MaterialReferenceTables profileTables(env.allocator);
    REQUIRE(ResolveMaterialReferenceTables(source, access, leaf, profileTables));
    REQUIRE(profileTables.subsurfaceProfiles.Size() == 2);
    CHECK(profileTables.subsurfaceProfiles[0] == rootProfile);
    CHECK(profileTables.subsurfaceProfiles[1] == layerProfile);
    CHECK(profileTables.textures.Size() == 2);
    // 물리 재질 번호 공간도 같다(Docs/Design/MaterialSystem 21.5절).
    REQUIRE(profileTables.physicalMaterials.Size() == 2);
    CHECK(profileTables.physicalMaterials[0] == rootPhysical);
    CHECK(profileTables.physicalMaterials[1] == layerPhysical);
    // 루트에서 풀면 레이어 표가 없다.
    MaterialReferenceTables rootTables(env.allocator);
    REQUIRE(ResolveMaterialReferenceTables(source, access, root, rootTables));
    REQUIRE(rootTables.subsurfaceProfiles.Size() == 1);
    CHECK(rootTables.subsurfaceProfiles[0] == rootProfile);
    REQUIRE(rootTables.physicalMaterials.Size() == 1);
    CHECK(rootTables.physicalMaterials[0] == rootPhysical);
    CHECK(rootTables.toonProfiles.IsEmpty());
    CHECK(rootTables.specularProfiles.IsEmpty());

    // 변형 표의 텍스처 번호도 번호 공간 범위 안이어야 하고, 표는 정렬·유일이어야 한다.
    REQUIRE(fillPermutation(variant, 3, true));
    CHECK(resolve(leaf).Error() == ErrorCode::CorruptData);
    REQUIRE(asset_test::WithBorrow<MaterialInstance>(
        source, variant, [](MaterialInstance& value) noexcept {
            Array<material::MaterialParameterInfo>& table = value.staticPermutation.parameters;
            table[1].texture = 0;
            table[1].key.parameterId = table[0].key.parameterId;
            return true;
        }));
    CHECK(resolve(leaf).Error() == ErrorCode::CorruptData);
    CHECK(warnings.Take() >= 1);
}

// IGD55: 쿠킹 표가 없는 인스턴스 사슬에 부르는 쪽이 만든 표를 준다. override 규칙은
// ResolveMaterialInstanceParameters와 같고 잎의 static override를 경고하지 않는다. 인스턴스의 변형
// 표(staticPermutation)와 루트 표는 보지 않는다.
TEST(MaterialInstance_AppliesOverridesOnGivenTable) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready());
    REQUIRE(RegisterMaterialTypes(env.modules));
    ObjectRegistry& source = *env.source;
    const ObjectAccessContext access = source.OwnerAccess();
    InstanceWarnings warnings;
    REQUIRE(warnings.started);
    RootRef<Package> packages[4];
    const ObjectHandle root = MakeAsset<Material>(env, 0x6e0, packages[0]);
    const ObjectHandle mid = MakeAsset<MaterialInstance>(env, 0x6e1, packages[1]);
    const ObjectHandle leaf = MakeAsset<MaterialInstance>(env, 0x6e2, packages[2]);
    const ObjectHandle texture = MakeAsset<Texture2D>(env, 0x6e3, packages[3]);
    REQUIRE(!root.IsNull() && !mid.IsNull() && !leaf.IsNull() && !texture.IsNull());
    const auto fill = [&](ObjectHandle instance, ObjectHandle parent, float scalarValue,
                          bool withStatic) noexcept {
        return asset_test::WithBorrow<MaterialInstance>(
            source, instance, [&](MaterialInstance& value) noexcept {
                material::ScalarParameterOverride scalar(value.scalarOverrides.GetAllocator());
                SetKey(scalar.key, ScalarId);
                scalar.value = scalarValue;
                material::StaticSwitchOverride flag(value.staticSwitchOverrides.GetAllocator());
                return source.SetReference(access, instance, value.parent, parent).IsOk() &&
                       value.scalarOverrides.TryPushBack(Move(scalar)).IsOk() &&
                       (!withStatic || value.staticSwitchOverrides.TryPushBack(Move(flag)).IsOk());
            });
    };
    REQUIRE(fill(mid, root, MidScalar, false) && fill(leaf, mid, LeafScalar, true));

    // 만든 표다(Scalar·Texture — 텍스처 번호는 준 참조 표의 0).
    Array<material::MaterialParameterInfo> table(env.allocator);
    const Guid ids[] = {ScalarId, TextureId};
    for (const Guid id : ids) {
        material::MaterialParameterInfo info(env.allocator);
        SetKey(info.key, id);
        const bool scalar = id == ScalarId;
        info.type = scalar ? material::MaterialParameterType::Scalar
                           : material::MaterialParameterType::Texture;
        info.defaults[0] = scalar ? RootScalar : 0.0;
        info.texture = scalar ? material::NoMaterialReference : 0;
        REQUIRE(table.TryPushBack(Move(info)));
    }

    MaterialReferenceTables referenced(env.allocator);
    REQUIRE(referenced.textures.TryPushBack(texture));
    Array<material::MaterialParameterInfo> parameters(env.allocator);
    Array<ObjectHandle> textures(env.allocator);
    const auto apply = [&](ObjectHandle material) noexcept {
        return ApplyMaterialInstanceOverrides(source, access, material, table.View(), referenced,
                                              parameters, textures);
    };
    REQUIRE(apply(leaf));
    REQUIRE(parameters.Size() == 2 && textures.Size() == 2);
    CHECK(parameters[0].defaults[0] == static_cast<double>(LeafScalar));
    CHECK(textures[0].IsNull());
    CHECK(textures[1] == texture);
    CHECK(warnings.Take() == 0);
    // 준 표는 바뀌지 않는다.
    CHECK(table[0].defaults[0] == RootScalar);

    REQUIRE(apply(mid));
    CHECK(parameters[0].defaults[0] == static_cast<double>(MidScalar));
    REQUIRE(apply(root));
    CHECK(parameters[0].defaults[0] == RootScalar);

    CHECK(apply(ObjectHandle{}).Error() == ErrorCode::InvalidArgument);
    CHECK(apply(texture).Error() == ErrorCode::TypeMismatch);
    // 참조 표 밖 번호·정렬이 깨진 표는 CorruptData다.
    table[1].texture = 1;
    CHECK(apply(leaf).Error() == ErrorCode::CorruptData);
    table[1].texture = 0;
    SetKey(table[1].key, ScalarId);
    CHECK(apply(leaf).Error() == ErrorCode::CorruptData);
}

// 글꼴 파라미터(6.15절 3항): 인스턴스의 글꼴 override는 고른 페이지의 텍스처로 풀리고 잎에 가까운
// 것이 이긴다. 쓸 수 없는 override(OnDemand 글꼴, 음수·큰 페이지, 빈 페이지 칸)는 경고 하나를
// 남기고 그 override만 버려 부모 값이 남는다. 글꼴이 비면 override가 아니라 경고도 없다. 글꼴
// override는 글꼴 파라미터에만, 텍스처 override는 보통 텍스처 파라미터에만 적용한다.
TEST(MaterialInstance_ResolvesFontParameters) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready());
    REQUIRE(RegisterMaterialTypes(env.modules));
    ObjectRegistry& source = *env.source;
    const ObjectAccessContext access = source.OwnerAccess();
    InstanceWarnings warnings;
    REQUIRE(warnings.started);
    RootRef<Package> packages[9];
    const ObjectHandle root = MakeAsset<Material>(env, 0x6f0, packages[0]);
    const ObjectHandle mid = MakeAsset<MaterialInstance>(env, 0x6f1, packages[1]);
    const ObjectHandle leaf = MakeAsset<MaterialInstance>(env, 0x6f2, packages[2]);
    const ObjectHandle rootPage = MakeAsset<Texture2D>(env, 0x6f3, packages[3]);
    const ObjectHandle firstPage = MakeAsset<Texture2D>(env, 0x6f4, packages[4]);
    const ObjectHandle secondPage = MakeAsset<Texture2D>(env, 0x6f5, packages[5]);
    const ObjectHandle prebaked = MakeAsset<Font>(env, 0x6f6, packages[6]);
    const ObjectHandle onDemand = MakeAsset<Font>(env, 0x6f7, packages[7]);
    const ObjectHandle emptyPage = MakeAsset<Font>(env, 0x6f8, packages[8]);
    REQUIRE(!root.IsNull() && !mid.IsNull() && !leaf.IsNull() && !rootPage.IsNull() &&
            !firstPage.IsNull() && !secondPage.IsNull() && !prebaked.IsNull() &&
            !onDemand.IsNull() && !emptyPage.IsNull());
    REQUIRE(asset_test::WithBorrow<Font>(source, prebaked, [&](Font& value) noexcept {
        value.cacheType = FontCacheType::Prebaked;
        return source.AddReference(access, prebaked, value.prebaked.pages, firstPage).IsOk() &&
               source.AddReference(access, prebaked, value.prebaked.pages, secondPage).IsOk();
    }));
    REQUIRE(asset_test::WithBorrow<Font>(source, emptyPage, [&](Font& value) noexcept {
        value.cacheType = FontCacheType::Prebaked;
        return source.AddReference(access, emptyPage, value.prebaked.pages, ObjectHandle{}).IsOk();
    }));
    // 텍스처 파라미터와 글꼴 파라미터가 같은 텍스처를 기본값으로 둔다.
    REQUIRE(asset_test::WithBorrow<Material>(source, root, [&](Material& value) noexcept {
        return source.AddReference(access, root, value.referencedTextures, rootPage).IsOk() &&
               AddParameter(value, TextureId, material::MaterialParameterType::Texture, 0.0, 0) &&
               AddFontParameter(value, FontId, 0);
    }));
    REQUIRE(asset_test::WithBorrow<MaterialInstance>(
        source, mid, [&](MaterialInstance& value) noexcept {
            return source.SetReference(access, mid, value.parent, root).IsOk();
        }));
    REQUIRE(asset_test::WithBorrow<MaterialInstance>(
        source, leaf, [&](MaterialInstance& value) noexcept {
            return source.SetReference(access, leaf, value.parent, mid).IsOk();
        }));

    Array<material::MaterialParameterInfo> parameters(env.allocator);
    Array<ObjectHandle> textures(env.allocator);
    const auto resolve = [&](ObjectHandle material) noexcept {
        return ResolveMaterialInstanceParameters(source, access, material, parameters, textures)
                   .IsOk() &&
               textures.Size() == 2;
    };
    constexpr usize TextureSlot = 0;
    constexpr usize FontSlot = 1;
    REQUIRE(resolve(leaf));
    CHECK(textures[TextureSlot] == rootPage && textures[FontSlot] == rootPage);
    CHECK(parameters[FontSlot].isFont && !parameters[TextureSlot].isFont);
    CHECK(warnings.Take() == 0);

    REQUIRE(AddFontOverride(source, mid, FontId, prebaked, 1));
    REQUIRE(resolve(leaf));
    CHECK(textures[TextureSlot] == rootPage && textures[FontSlot] == secondPage);
    CHECK(warnings.Take() == 0);

    // 잎의 override 하나마다의 결과다. 버리면 mid의 값(secondPage)이 남는다.
    const struct {
        ObjectHandle font;
        int32 page;
        ObjectHandle expected;
        uint32 warnings;
    } cases[] = {{prebaked, 0, firstPage, 0},        {ObjectHandle{}, 0, secondPage, 0},
                 {ObjectHandle{}, 7, secondPage, 0}, {onDemand, 0, secondPage, 1},
                 {prebaked, -1, secondPage, 1},      {prebaked, 2, secondPage, 1},
                 {emptyPage, 0, secondPage, 1}};
    for (const auto& testCase : cases) {
        REQUIRE(asset_test::WithBorrow<MaterialInstance>(
            source, leaf, [&](MaterialInstance& value) noexcept {
                return source.ClearElements(access, leaf, value.fontOverrides).IsOk();
            }));
        REQUIRE(AddFontOverride(source, leaf, FontId, testCase.font, testCase.page));
        REQUIRE(resolve(leaf));
        CHECK(textures[FontSlot] == testCase.expected);
        CHECK(textures[TextureSlot] == rootPage);
        CHECK(warnings.Take() == testCase.warnings);
    }

    // 종류가 어긋난 override는 둘 다 버린다: 글꼴 값을 텍스처 파라미터에, 텍스처 값을 글꼴
    // 파라미터에.
    REQUIRE(asset_test::WithBorrow<MaterialInstance>(
        source, leaf, [&](MaterialInstance& value) noexcept {
            auto index = source.AddElement(access, leaf, value.textureOverrides);
            if (!index || !source.ClearElements(access, leaf, value.fontOverrides)) {
                return false;
            }

            SetKey(value.textureOverrides[index.Value()].key, FontId);
            return source
                .SetElementReference(access, leaf, value.textureOverrides, index.Value(),
                                     value.textureOverrides[index.Value()].value, firstPage)
                .IsOk();
        }));
    REQUIRE(AddFontOverride(source, leaf, TextureId, prebaked, 0));
    REQUIRE(resolve(leaf));
    CHECK(textures[TextureSlot] == rootPage && textures[FontSlot] == secondPage);
    CHECK(warnings.Take() == 2);
}

// ListMaterialFontParameters(6.15절 5항): 표의 글꼴 파라미터 키만 표 순서로 준다(함수 호출 범위의
// 것도). 인스턴스를 거치면 표의 주인을 찾고, static 변형이면 그 인스턴스의 표를 본다. 표에 Font
// 종류가 있거나 텍스처가 아닌 항목에 글꼴 표시가 있으면 CorruptData다.
TEST(Material_ListFontParameters) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready());
    REQUIRE(RegisterMaterialTypes(env.modules));
    ObjectRegistry& source = *env.source;
    const ObjectAccessContext access = source.OwnerAccess();
    InstanceWarnings warnings;
    REQUIRE(warnings.started);
    RootRef<Package> packages[5];
    const ObjectHandle root = MakeAsset<Material>(env, 0x6fa, packages[0]);
    const ObjectHandle variant = MakeAsset<MaterialInstance>(env, 0x6fb, packages[1]);
    const ObjectHandle leaf = MakeAsset<MaterialInstance>(env, 0x6fc, packages[2]);
    const ObjectHandle orphan = MakeAsset<MaterialInstance>(env, 0x6fd, packages[3]);
    const ObjectHandle texture = MakeAsset<Texture2D>(env, 0x6fe, packages[4]);
    REQUIRE(!root.IsNull() && !variant.IsNull() && !leaf.IsNull() && !orphan.IsNull() &&
            !texture.IsNull());
    const Guid call{0x6f, 9};
    REQUIRE(asset_test::WithBorrow<Material>(source, root, [&](Material& value) noexcept {
        using material::MaterialParameterType;
        if (!AddParameter(value, ScalarId, MaterialParameterType::Scalar, RootScalar) ||
            !AddParameter(value, TextureId, MaterialParameterType::Texture, 0.0) ||
            !AddFontParameter(value, FontId) || !AddFontParameter(value, FontId)) {
            return false;
        }

        material::ParameterScope& scope = value.parameters.Last().key.scope;
        scope.kind = material::ParameterScopeKind::FunctionCall;
        return scope.callPath.TryPushBack(call).IsOk();
    }));
    REQUIRE(asset_test::WithBorrow<MaterialInstance>(
        source, variant, [&](MaterialInstance& value) noexcept {
            return source.SetReference(access, variant, value.parent, root).IsOk();
        }));
    REQUIRE(asset_test::WithBorrow<MaterialInstance>(
        source, leaf, [&](MaterialInstance& value) noexcept {
            return source.SetReference(access, leaf, value.parent, variant).IsOk();
        }));

    Array<material::ParameterKey> keys(env.allocator);
    const auto list = [&](ObjectHandle material) noexcept {
        return ListMaterialFontParameters(source, access, material, keys);
    };
    for (const ObjectHandle material : {root, variant, leaf}) {
        REQUIRE(list(material));
        REQUIRE(keys.Size() == 2);
        CHECK(keys[0].parameterId == FontId && keys[0].scope.callPath.IsEmpty());
        CHECK(keys[1].parameterId == FontId && keys[1].scope.callPath.Size() == 1);
        CHECK(keys[1].scope.callPath[0] == call);
    }

    // 변형의 표에는 글꼴 파라미터가 하나다.
    REQUIRE(asset_test::WithBorrow<MaterialInstance>(
        source, variant, [&](MaterialInstance& value) noexcept {
            MaterialStaticPermutation& permutation = value.staticPermutation;
            material::MaterialParameterInfo info(permutation.parameters.GetAllocator());
            SetKey(info.key, FontId);
            info.type = material::MaterialParameterType::Texture;
            info.isFont = true;
            material::MaterialArtifact made(permutation.artifacts.GetAllocator());
            return permutation.parameters.TryPushBack(Move(info)).IsOk() &&
                   permutation.artifacts.TryPushBack(Move(made)).IsOk();
        }));
    REQUIRE(list(leaf));
    CHECK(keys.Size() == 1);
    REQUIRE(list(root));
    CHECK(keys.Size() == 2);

    CHECK(list(ObjectHandle{}).Error() == ErrorCode::InvalidArgument);
    CHECK(list(texture).Error() == ErrorCode::TypeMismatch);
    CHECK(list(orphan).Error() == ErrorCode::NotFound);
    const auto setLast = [&](material::MaterialParameterType type, bool isFont) noexcept {
        return asset_test::WithBorrow<Material>(source, root, [&](Material& value) noexcept {
            value.parameters.Last().type = type;
            value.parameters.Last().isFont = isFont;
            return true;
        });
    };
    REQUIRE(setLast(material::MaterialParameterType::Font, false));
    CHECK(list(root).Error() == ErrorCode::CorruptData);
    REQUIRE(setLast(material::MaterialParameterType::Scalar, true));
    CHECK(list(root).Error() == ErrorCode::CorruptData);
}

// MS12a2(6.14절 3항): SVT 파라미터는 텍스처와 같은 규칙이다 — 잎에 가까운 null 아닌 override가
// 이기고(한 인스턴스 안에서는 처음 것), 없으면 주인 SVT 번호 공간(루트
// referencedSparseVolumeTextures
// ++ 사슬 layerSparseVolumeTextures)의 기본값, null 기본값은 null이다. SVT override는 더는
// "적용하지 않음" Warning·선행 검사 대상이 아니다. FindFirstSparseVolumeTextureParameter는 주인
// 표의 ParameterKey 순 처음 SVT 항목의 같은 값을 돌려주고, SVT 파라미터가 없거나 값이 null이면
// null, 번호가 번호 공간 밖이면 CorruptData다.
TEST(MaterialInstance_ResolvesSparseVolumeTextureParameters) {
    constexpr Guid FirstVolumeId{0x6e, 1};
    constexpr Guid SecondVolumeId{0x6e, 2};
    asset_test::AssetEnv env;
    REQUIRE(env.Ready());
    REQUIRE(RegisterMaterialTypes(env.modules));
    ObjectRegistry& source = *env.source;
    const ObjectAccessContext access = source.OwnerAccess();
    InstanceWarnings warnings;
    REQUIRE(warnings.started);
    RootRef<Package> packages[8];
    const ObjectHandle root = MakeAsset<Material>(env, 0x6e0, packages[0]);
    const ObjectHandle mid = MakeAsset<MaterialInstance>(env, 0x6e1, packages[1]);
    const ObjectHandle leaf = MakeAsset<MaterialInstance>(env, 0x6e2, packages[2]);
    const ObjectHandle variant = MakeAsset<MaterialInstance>(env, 0x6e3, packages[3]);
    const ObjectHandle rootVolume = MakeAsset<StaticSparseVolumeTexture>(env, 0x6e4, packages[4]);
    const ObjectHandle overrideVolume =
        MakeAsset<AnimatedSparseVolumeTexture>(env, 0x6e5, packages[5]);
    const ObjectHandle layerVolume = MakeAsset<StaticSparseVolumeTexture>(env, 0x6e6, packages[6]);
    const ObjectHandle plain = MakeAsset<Material>(env, 0x6e7, packages[7]);
    REQUIRE(!root.IsNull() && !mid.IsNull() && !leaf.IsNull() && !variant.IsNull() &&
            !rootVolume.IsNull() && !overrideVolume.IsNull() && !layerVolume.IsNull() &&
            !plain.IsNull());

    // 루트 표(키 순): Scalar, 첫 SVT(기본 0번), 둘째 SVT(기본 null).
    REQUIRE(asset_test::WithBorrow<Material>(source, root, [&](Material& value) noexcept {
        using material::MaterialParameterType;
        return source.AddReference(access, root, value.referencedSparseVolumeTextures, rootVolume)
                   .IsOk() &&
               AddParameter(value, ScalarId, MaterialParameterType::Scalar, RootScalar) &&
               AddParameter(value, FirstVolumeId, MaterialParameterType::SparseVolumeTexture, 0.0,
                            0) &&
               AddParameter(value, SecondVolumeId, MaterialParameterType::SparseVolumeTexture, 0.0);
    }));

    Array<material::MaterialParameterInfo> parameters(env.allocator);
    Array<ObjectHandle> textures(env.allocator);
    const auto resolve = [&](ObjectHandle material) noexcept {
        return ResolveMaterialInstanceParameters(source, access, material, parameters, textures);
    };

    REQUIRE(resolve(root));
    REQUIRE(textures.Size() == 3);
    CHECK(textures[0].IsNull());
    CHECK(textures[1] == rootVolume);
    CHECK(textures[2].IsNull());
    CHECK(parameters[1].texture == 0);
    auto rootFirst = FindFirstSparseVolumeTextureParameter(source, access, root);
    REQUIRE(rootFirst);
    CHECK(rootFirst.Value() == rootVolume);

    // mid: 첫 SVT에 null override(건너뜀)·override·나중 override(처음 것이 이긴다), 둘째 SVT에 다른
    // override. leaf: override 없음.
    const auto addVolumeOverride = [&](MaterialInstance& value, ObjectHandle owner, Guid id,
                                       ObjectHandle volume) noexcept {
        auto index = source.AddElement(access, owner, value.sparseVolumeTextureOverrides);
        if (!index) {
            return false;
        }

        SetKey(value.sparseVolumeTextureOverrides[index.Value()].key, id);
        return volume.IsNull() ||
               source
                   .SetElementReference(
                       access, owner, value.sparseVolumeTextureOverrides, index.Value(),
                       value.sparseVolumeTextureOverrides[index.Value()].value, volume)
                   .IsOk();
    };
    REQUIRE(asset_test::WithBorrow<MaterialInstance>(
        source, mid, [&](MaterialInstance& value) noexcept {
            return source.SetReference(access, mid, value.parent, root).IsOk() &&
                   addVolumeOverride(value, mid, FirstVolumeId, ObjectHandle{}) &&
                   addVolumeOverride(value, mid, FirstVolumeId, overrideVolume) &&
                   addVolumeOverride(value, mid, FirstVolumeId, layerVolume) &&
                   addVolumeOverride(value, mid, SecondVolumeId, layerVolume);
        }));
    REQUIRE(asset_test::WithBorrow<MaterialInstance>(
        source, leaf, [&](MaterialInstance& value) noexcept {
            return source.SetReference(access, leaf, value.parent, mid).IsOk();
        }));

    REQUIRE(resolve(leaf));
    REQUIRE(textures.Size() == 3);
    CHECK(textures[1] == overrideVolume);
    CHECK(textures[2] == layerVolume);
    // 번호는 그대로다(override는 textures에만 든다).
    CHECK(parameters[1].texture == 0);
    CHECK(parameters[2].texture == material::NoMaterialReference);
    auto leafFirst = FindFirstSparseVolumeTextureParameter(source, access, leaf);
    REQUIRE(leafFirst);
    CHECK(leafFirst.Value() == overrideVolume);
    CHECK(warnings.Take() == 0);
    REQUIRE(asset_test::WithBorrow<MaterialInstance>(
        source, mid, [&](MaterialInstance& value) noexcept {
            Array<MaterialPrerequisiteUse> uses(env.allocator);
            return CollectUsedPrerequisites(value, uses).IsOk() && uses.IsEmpty();
        }));

    // SVT 파라미터가 없으면 null, 첫 SVT의 기본값이 null이고 override가 없으면 null이다.
    auto none = FindFirstSparseVolumeTextureParameter(source, access, plain);
    REQUIRE(none);
    CHECK(none.Value().IsNull());
    REQUIRE(asset_test::WithBorrow<Material>(source, plain, [&](Material& value) noexcept {
        return AddParameter(value, FirstVolumeId,
                            material::MaterialParameterType::SparseVolumeTexture, 0.0);
    }));
    auto empty = FindFirstSparseVolumeTextureParameter(source, access, plain);
    REQUIRE(empty);
    CHECK(empty.Value().IsNull());

    // 레이어 번호 공간: 변형 주인의 SVT 번호 1은 루트 표(1개) 뒤 layerSparseVolumeTextures[0]이다.
    const auto fillVariant = [&](uint32 number) noexcept {
        return asset_test::WithBorrow<MaterialInstance>(
            source, variant, [&](MaterialInstance& value) noexcept {
                MaterialStaticPermutation& permutation = value.staticPermutation;
                permutation.parameters.Clear();
                permutation.artifacts.Clear();
                material::MaterialParameterInfo info(permutation.parameters.GetAllocator());
                SetKey(info.key, FirstVolumeId);
                info.type = material::MaterialParameterType::SparseVolumeTexture;
                info.texture = number;
                material::MaterialArtifact made(permutation.artifacts.GetAllocator());
                return permutation.parameters.TryPushBack(Move(info)).IsOk() &&
                       permutation.artifacts.TryPushBack(Move(made)).IsOk();
            });
    };
    REQUIRE(fillVariant(1));
    REQUIRE(asset_test::WithBorrow<MaterialInstance>(
        source, variant, [&](MaterialInstance& value) noexcept {
            return source.SetReference(access, variant, value.parent, root).IsOk() &&
                   source
                       .AddReference(access, variant, value.layerSparseVolumeTextures, layerVolume)
                       .IsOk();
        }));
    MaterialReferenceTables tables(env.allocator);
    REQUIRE(ResolveMaterialReferenceTables(source, access, variant, tables));
    REQUIRE(tables.sparseVolumeTextures.Size() == 2);
    CHECK(tables.sparseVolumeTextures[0] == rootVolume);
    CHECK(tables.sparseVolumeTextures[1] == layerVolume);
    auto layered = resolve(variant);
    REQUIRE(layered && layered.Value().artifactOwner == variant);
    REQUIRE(textures.Size() == 1);
    CHECK(textures[0] == layerVolume);
    auto variantFirst = FindFirstSparseVolumeTextureParameter(source, access, variant);
    REQUIRE(variantFirst);
    CHECK(variantFirst.Value() == layerVolume);

    // 번호가 번호 공간 밖이면 손상이다(해석과 첫 SVT 모두).
    REQUIRE(fillVariant(2));
    CHECK(resolve(variant).Error() == ErrorCode::CorruptData);
    CHECK(FindFirstSparseVolumeTextureParameter(source, access, variant).Error() ==
          ErrorCode::CorruptData);
    CHECK(warnings.Take() >= 2);
    CHECK(FindFirstSparseVolumeTextureParameter(source, access, ObjectHandle{}).Error() ==
          ErrorCode::InvalidArgument);
}

// VT5a(VirtualTexture 7.5절 4·5번): 가상 텍스처 파라미터도 잎에 가까운 null 아닌 override가 이기고,
// 없으면 주인 번호 공간(루트 referencedVirtualTextures ++ 사슬 layerVirtualTextures)의 기본값이다.
// 내용의 종류가 지금 값과 다른 override는 Warning을 남기고 부모의 값을 쓴다. 기본값이 null이면 견줄
// 것이 없으므로 그대로 쓴다. 가상 텍스처 override는 "적용하지 않음" Warning·선행 검사 대상이
// 아니다.
TEST(MaterialInstance_ResolvesVirtualTextureParameters) {
    constexpr Guid GroundId{0x6f, 1};
    constexpr Guid DetailId{0x6f, 2};
    asset_test::AssetEnv env;
    REQUIRE(env.Ready());
    REQUIRE(RegisterMaterialTypes(env.modules));
    ObjectRegistry& source = *env.source;
    const ObjectAccessContext access = source.OwnerAccess();
    InstanceWarnings warnings;
    REQUIRE(warnings.started);
    RootRef<Package> packages[8];
    const ObjectHandle root = MakeAsset<Material>(env, 0x6f0, packages[0]);
    const ObjectHandle mid = MakeAsset<MaterialInstance>(env, 0x6f1, packages[1]);
    const ObjectHandle leaf = MakeAsset<MaterialInstance>(env, 0x6f2, packages[2]);
    const ObjectHandle variant = MakeAsset<MaterialInstance>(env, 0x6f3, packages[3]);
    const ObjectHandle rootGround = MakeAsset<RuntimeVirtualTexture>(env, 0x6f4, packages[4]);
    const ObjectHandle otherGround = MakeAsset<RuntimeVirtualTexture>(env, 0x6f5, packages[5]);
    const ObjectHandle height = MakeAsset<RuntimeVirtualTexture>(env, 0x6f6, packages[6]);
    const ObjectHandle layerGround = MakeAsset<RuntimeVirtualTexture>(env, 0x6f7, packages[7]);
    REQUIRE(!root.IsNull() && !mid.IsNull() && !leaf.IsNull() && !variant.IsNull() &&
            !rootGround.IsNull() && !otherGround.IsNull() && !height.IsNull() &&
            !layerGround.IsNull());
    REQUIRE(asset_test::WithBorrow<RuntimeVirtualTexture>(
        source, height, [](RuntimeVirtualTexture& value) noexcept {
            value.content = VirtualTextureContent::WorldHeight;
            return true;
        }));

    // 루트 테이블(키 순): Scalar, ground(기본 0번), detail(기본 null).
    REQUIRE(asset_test::WithBorrow<Material>(source, root, [&](Material& value) noexcept {
        using material::MaterialParameterType;
        return source.AddReference(access, root, value.referencedVirtualTextures, rootGround)
                   .IsOk() &&
               AddParameter(value, ScalarId, MaterialParameterType::Scalar, RootScalar) &&
               AddParameter(value, GroundId, MaterialParameterType::RuntimeVirtualTexture, 0.0,
                            0) &&
               AddParameter(value, DetailId, MaterialParameterType::RuntimeVirtualTexture, 0.0);
    }));

    Array<material::MaterialParameterInfo> parameters(env.allocator);
    Array<ObjectHandle> textures(env.allocator);
    const auto resolve = [&](ObjectHandle material) noexcept {
        return ResolveMaterialInstanceParameters(source, access, material, parameters, textures);
    };
    REQUIRE(resolve(root));
    REQUIRE(textures.Size() == 3);
    CHECK(textures[0].IsNull());
    CHECK(textures[1] == rootGround);
    CHECK(textures[2].IsNull());

    const auto addOverride = [&](MaterialInstance& value, ObjectHandle owner, Guid id,
                                 ObjectHandle texture) noexcept {
        auto index = source.AddElement(access, owner, value.virtualTextureOverrides);
        if (!index) {
            return false;
        }

        SetKey(value.virtualTextureOverrides[index.Value()].key, id);
        return texture.IsNull() ||
               source
                   .SetElementReference(access, owner, value.virtualTextureOverrides, index.Value(),
                                        value.virtualTextureOverrides[index.Value()].value, texture)
                   .IsOk();
    };
    // mid: ground에 null(건너뜀)과 같은 내용의 override, detail에 높이(기본값이 없어 견줄 것이
    // 없다).
    REQUIRE(asset_test::WithBorrow<MaterialInstance>(
        source, mid, [&](MaterialInstance& value) noexcept {
            return source.SetReference(access, mid, value.parent, root).IsOk() &&
                   addOverride(value, mid, GroundId, ObjectHandle{}) &&
                   addOverride(value, mid, GroundId, otherGround) &&
                   addOverride(value, mid, DetailId, height);
        }));
    REQUIRE(asset_test::WithBorrow<MaterialInstance>(
        source, leaf, [&](MaterialInstance& value) noexcept {
            return source.SetReference(access, leaf, value.parent, mid).IsOk();
        }));
    REQUIRE(resolve(leaf));
    REQUIRE(textures.Size() == 3);
    CHECK(textures[1] == otherGround);
    CHECK(textures[2] == height);
    // 번호는 그대로다(override는 textures에만 든다).
    CHECK(parameters[1].texture == 0);
    CHECK(parameters[2].texture == material::NoMaterialReference);
    CHECK(warnings.Take() == 0);
    REQUIRE(asset_test::WithBorrow<MaterialInstance>(
        source, mid, [&](MaterialInstance& value) noexcept {
            Array<MaterialPrerequisiteUse> uses(env.allocator);
            return CollectUsedPrerequisites(value, uses).IsOk() && uses.IsEmpty();
        }));

    // 내용이 다른 override는 하나마다 Warning이고 mid의 값이 남는다.
    REQUIRE(asset_test::WithBorrow<MaterialInstance>(
        source, leaf, [&](MaterialInstance& value) noexcept {
            return addOverride(value, leaf, GroundId, height) &&
                   addOverride(value, leaf, DetailId, rootGround);
        }));
    REQUIRE(resolve(leaf));
    CHECK(textures[1] == otherGround);
    CHECK(textures[2] == height);
    CHECK(warnings.Take() == 2);

    // 페이지 테이블의 방식만 달라도 부모의 값을 쓴다.
    const auto setOtherAdaptive = [&](bool isAdaptive) noexcept {
        return asset_test::WithBorrow<RuntimeVirtualTexture>(
            source, otherGround, [&](RuntimeVirtualTexture& value) noexcept {
                value.isAdaptive = isAdaptive;
                return true;
            });
    };
    REQUIRE(setOtherAdaptive(true));
    REQUIRE(resolve(mid));
    CHECK(textures[1] == rootGround);
    CHECK(textures[2] == height);
    CHECK(warnings.Take() == 1);
    REQUIRE(setOtherAdaptive(false));

    // 레이어 번호 공간: 변형 주인의 번호 1은 루트 테이블(1개) 뒤 layerVirtualTextures[0]이다.
    const auto fillVariant = [&](uint32 number) noexcept {
        return asset_test::WithBorrow<MaterialInstance>(
            source, variant, [&](MaterialInstance& value) noexcept {
                MaterialStaticPermutation& permutation = value.staticPermutation;
                permutation.parameters.Clear();
                permutation.artifacts.Clear();
                material::MaterialParameterInfo info(permutation.parameters.GetAllocator());
                SetKey(info.key, GroundId);
                info.type = material::MaterialParameterType::RuntimeVirtualTexture;
                info.texture = number;
                material::MaterialArtifact made(permutation.artifacts.GetAllocator());
                return permutation.parameters.TryPushBack(Move(info)).IsOk() &&
                       permutation.artifacts.TryPushBack(Move(made)).IsOk();
            });
    };
    REQUIRE(fillVariant(1));
    REQUIRE(asset_test::WithBorrow<MaterialInstance>(
        source, variant, [&](MaterialInstance& value) noexcept {
            return source.SetReference(access, variant, value.parent, root).IsOk() &&
                   source.AddReference(access, variant, value.layerVirtualTextures, layerGround)
                       .IsOk();
        }));
    MaterialReferenceTables tables(env.allocator);
    REQUIRE(ResolveMaterialReferenceTables(source, access, variant, tables));
    REQUIRE(tables.virtualTextures.Size() == 2);
    CHECK(tables.virtualTextures[0] == rootGround);
    CHECK(tables.virtualTextures[1] == layerGround);
    auto layered = resolve(variant);
    REQUIRE(layered && layered.Value().artifactOwner == variant);
    REQUIRE(textures.Size() == 1);
    CHECK(textures[0] == layerGround);

    // 번호가 번호 공간 밖이면 손상이다.
    REQUIRE(fillVariant(2));
    CHECK(resolve(variant).Error() == ErrorCode::CorruptData);
    CHECK(warnings.Take() >= 1);
}

} // namespace material_instance_parameters_tests_file
