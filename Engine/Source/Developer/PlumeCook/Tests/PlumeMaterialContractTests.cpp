#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../AssetDatabase/Tests/MemoryFileSystem.h"
#include "PlumeSystemCookTestScene.h"

#include <AssetDatabase/AssetIndex.h>
#include <Base/InitializerList.h>
#include <AssetDatabase/ProjectLayout.h>
#include <AssetRuntime/AssetTypeHooks.h>
#include <AssetRuntime/PackageTags.h>
#include <AssetRuntime/Tests/AssetTestSupport.h>
#include <Material/Material.generated.h>
#include <Material/MaterialBase.generated.h>
#include <Material/Material.h>
#include <Material/MaterialModule.h>
#include <MaterialCook/MaterialUsageDerivation.h>
#include <MaterialSchema/VertexInputUsage.h>
#include <Plume/PlumeEmitterSlot.h>
#include <Plume/PlumeMeshRendererProperties.generated.h>
#include <Plume/PlumeMeshRendererProperties.h>
#include <Plume/PlumeRendererProperties.generated.h>
#include <Plume/PlumeRendererProperties.h>
#include <Plume/PlumeRibbonRendererProperties.generated.h>
#include <Plume/PlumeRibbonRendererProperties.h>
#include <Plume/PlumeSpriteRendererProperties.generated.h>
#include <Plume/PlumeSpriteRendererProperties.h>
#include <Plume/PlumeSystemRenderers.h>
#include <PlumeCook/PlumeMaterialVertexInput.h>
#include <PlumeSchema/PlumeAssetHooks.h>
#include <PlumeSchema/PlumeCookOutTags.h>

// PU6d1 머티리얼 사용 대상 태그 시험이다(Docs/Design/Plume/10-Renderers/
// 10.19-Pu6dMaterialContract.ko.md 10.19.3·10.19.6절): 쿠킹 범위 렌더러 목록(켜진 slot·시스템
// 패키지 안 사본·고른 판·렌더러 번호), 시스템 태그 hook의 VertexInputType=PlumeSprite(켜진
// Sprite만, 꺼진 렌더러·꺼진 slot·따로 패키지 이미터·고르지 않은 판은 없음), 머티리얼 정점 입력
// 판정(선언·색인 유도), 저장한 시스템 태그가 색인을 거쳐 렌더러 머티리얼의 유도 목록에 닿음.
namespace rocks::plume_material_contract_test {

using namespace rocks::plume_system_cook_test;

namespace {

// 고르지 않는 이미터 판 id다.
constexpr uint64 ContractOtherVersionLow = 0x7701;
// 렌더러 머티리얼 패키지 id다.
constexpr uint64 ContractMaterialLow = 0x7703;

// version에 Sprite 렌더러를 더한다.
ObjectHandle AddSprite(SystemCookScene& scene, ObjectHandle version, StringView name) noexcept {
    const ObjectHandle made = scene.NewInner<PlumeSpriteRendererProperties>(version, name);
    scene.AddRef(version, &PlumeEmitterVersion::renderers, made);
    return made;
}

// 시스템 태그를 모은다.
Array<PackageTag> SystemTags(SystemCookScene& scene) noexcept {
    AssetTypeHookTable hooks(scene.env.allocator, scene.env.types);
    Array<AssetTypeHookRegistration> tokens(scene.env.allocator);
    Need(RegisterPlumeAssetHooks(hooks, tokens).IsOk(), "hooks were not registered");
    AssetTagSink sink(scene.env.allocator);
    Need(hooks
             .CollectTags(scene.Objects(), scene.Access(), scene.system, TypeIdOf<PlumeSystem>(),
                          scene.systemId, sink)
             .IsOk(),
         "tags were not collected");
    Array<PackageTag> out(scene.env.allocator);
    for (const PackageTag& tag : sink.Tags()) {
        PackageTag copy(scene.env.allocator);
        Need(copy.key.TryAssign(tag.key.View()).IsOk() &&
                 copy.value.TryAssign(tag.value.View()).IsOk() &&
                 out.TryPushBack(Move(copy)).IsOk(),
             "tag was not copied");
    }

    return out;
}

// tags에 key=value가 몇 번 있는가.
usize TagValueCount(Span<const PackageTag> tags, StringView key, StringView value) noexcept {
    usize count = 0;
    for (const PackageTag& tag : tags) {
        if (tag.key.View() == key && tag.value.View() == value) {
            ++count;
        }
    }

    return count;
}

// tags에 VertexInputType=PlumeSprite가 몇 번 있는가.
usize SpriteTagCount(Span<const PackageTag> tags) noexcept {
    return TagValueCount(tags, material::VertexInputTypeTagKey,
                         material::PlumeSpriteVertexInputName);
}

usize RibbonTagCount(Span<const PackageTag> tags) noexcept {
    return TagValueCount(tags, material::VertexInputTypeTagKey,
                         material::PlumeRibbonVertexInputName);
}

usize MeshTagCount(Span<const PackageTag> tags) noexcept {
    return TagValueCount(tags, material::MeshVertexInputTypeTagKey,
                         material::PlumeMeshVertexInputName);
}

// version에 Ribbon·Mesh 렌더러를 더한다.
template <class T>
ObjectHandle AddRenderer(SystemCookScene& scene, ObjectHandle version, StringView name) noexcept {
    const ObjectHandle made = scene.NewInner<T>(version, name);
    scene.AddRef(version, &PlumeEmitterVersion::renderers, made);
    return made;
}

// 패키지를 에디터 패키지로 써 files에 더한다(tags는 저장 태그 hook이 낸 것).
bool AddPackageFile(SystemCookScene& scene, asset_database_test::MemoryFileSystem& files,
                    StringView name, ObjectHandle package, Span<const PackageTag> tags) noexcept {
    Array<PackageTagInput> inputs(scene.env.allocator);
    for (const PackageTag& tag : tags) {
        if (!inputs.TryPushBack(PackageTagInput{tag.key.View(), tag.value.View()})) {
            return false;
        }
    }

    auto encoded = WritePackageTags(scene.env.allocator, inputs.View());
    if (!encoded) {
        return false;
    }

    PackageWriteOptions options = asset_test::EditorOptions();
    options.tags = encoded.Value().View();
    const Array<uint8> bytes =
        asset_test::Write(scene.env.allocator, scene.Objects(), package, options);
    return !bytes.IsEmpty() && files.AddFile(name, bytes.View());
}

} // namespace

TEST(PlumeMaterialContract_SystemRenderers) {
    SystemCookScene scene;
    REQUIRE(scene.ready);
    SystemCookShape shape;
    shape.callScript = false;
    scene.Build(shape);
    const ObjectHandle first = AddSprite(scene, scene.emitterVersion, "First");
    const ObjectHandle second = AddSprite(scene, scene.emitterVersion, "Second");
    const ObjectHandle third = AddSprite(scene, scene.emitterVersion, "Third");
    // 고르지 않는 판의 렌더러는 보지 않는다.
    const ObjectHandle other = scene.NewInner<PlumeEmitterVersion>(scene.emitter, "V2");
    scene.AddRef(scene.emitter, &PlumeEmitter::versions, other);
    scene.At<PlumeEmitterVersion>(other).version.id = SystemCookVersion(ContractOtherVersionLow);
    (void)AddSprite(scene, other, "Unchosen");

    Array<PlumeSystemRendererEntry> renderers(scene.env.allocator);
    REQUIRE(CollectPlumeSystemRenderers(scene.Objects(), scene.Access(), scene.system, renderers));
    REQUIRE(renderers.Size() == 3);
    const ObjectHandle expected[] = {first, second, third};
    for (usize index = 0; index < renderers.Size(); ++index) {
        CHECK(renderers[index].slot == 0);
        CHECK(renderers[index].renderer == index);
        CHECK(renderers[index].handle == expected[index]);
    }

    // slot이 그 판을 고르면 그 판의 렌더러다.
    scene.At<PlumeSystem>(scene.system).emitters[0].emitterVersion =
        SystemCookVersion(ContractOtherVersionLow);
    renderers.Clear();
    REQUIRE(CollectPlumeSystemRenderers(scene.Objects(), scene.Access(), scene.system, renderers));
    REQUIRE(renderers.Size() == 1);
    CHECK(renderers[0].renderer == 0);

    // 꺼진 slot은 보지 않는다.
    scene.At<PlumeSystem>(scene.system).emitters[0].enabled = false;
    renderers.Clear();
    REQUIRE(CollectPlumeSystemRenderers(scene.Objects(), scene.Access(), scene.system, renderers));
    CHECK(renderers.IsEmpty());

    // 인자 검사.
    CHECK(CollectPlumeSystemRenderers(scene.Objects(), scene.Access(), ObjectHandle{}, renderers)
              .Error() == ErrorCode::InvalidArgument);
    CHECK(!CollectPlumeSystemRenderers(scene.Objects(), scene.Access(), scene.emitter, renderers)
               .IsOk());
}

TEST(PlumeMaterialContract_SpriteUsageTag) {
    SystemCookScene scene;
    REQUIRE(scene.ready);
    SystemCookShape shape;
    shape.callScript = false;
    scene.Build(shape);

    // 렌더러가 없으면 태그가 없다.
    CHECK(SpriteTagCount(SystemTags(scene).View()) == 0);

    // 꺼진 Sprite만 있으면 없다.
    const ObjectHandle off = AddSprite(scene, scene.emitterVersion, "Off");
    scene.At<PlumeSpriteRendererProperties>(off).enabled = false;
    CHECK(SpriteTagCount(SystemTags(scene).View()) == 0);

    // 켜진 Sprite가 둘이어도 태그는 하나다.
    (void)AddSprite(scene, scene.emitterVersion, "On");
    (void)AddSprite(scene, scene.emitterVersion, "AlsoOn");
    CHECK(SpriteTagCount(SystemTags(scene).View()) == 1);

    // 꺼진 slot이면 없다.
    scene.At<PlumeSystem>(scene.system).emitters[0].enabled = false;
    CHECK(SpriteTagCount(SystemTags(scene).View()) == 0);
    scene.At<PlumeSystem>(scene.system).emitters[0].enabled = true;

    // 고르지 않은 판에만 있으면 없다.
    const ObjectHandle other = scene.NewInner<PlumeEmitterVersion>(scene.emitter, "V2");
    scene.AddRef(scene.emitter, &PlumeEmitter::versions, other);
    scene.At<PlumeEmitterVersion>(other).version.id = SystemCookVersion(ContractOtherVersionLow);
    scene.At<PlumeSystem>(scene.system).emitters[0].emitterVersion =
        SystemCookVersion(ContractOtherVersionLow);
    CHECK(SpriteTagCount(SystemTags(scene).View()) == 0);
    (void)AddSprite(scene, other, "OtherOn");
    CHECK(SpriteTagCount(SystemTags(scene).View()) == 1);
}

TEST(PlumeMaterialContract_NonSpriteNoTag) {
    SystemCookScene scene;
    REQUIRE(scene.ready);
    SystemCookShape shape;
    shape.callScript = false;
    scene.Build(shape);

    // 켜진 렌더러가 Sprite가 아니면 PlumeSprite 태그가 없다.
    const ObjectHandle mesh =
        scene.NewInner<PlumeMeshRendererProperties>(scene.emitterVersion, "Mesh");
    scene.AddRef(scene.emitterVersion, &PlumeEmitterVersion::renderers, mesh);
    CHECK(SpriteTagCount(SystemTags(scene).View()) == 0);

    // Sprite를 더하면 생긴다.
    (void)AddSprite(scene, scene.emitterVersion, "On");
    CHECK(SpriteTagCount(SystemTags(scene).View()) == 1);
}

// PU7e5a(10.21.6절): 켜진 Ribbon은 VertexInputType=PlumeRibbon, 켜진 Mesh는
// MeshVertexInputType=PlumeMesh를 종류마다 한 번 낸다. 꺼진 렌더러만 있으면 없고, 다른 종류의
// 태그를 내지 않는다.
TEST(PlumeMaterialContract_RibbonMeshUsageTags) {
    SystemCookScene scene;
    REQUIRE(scene.ready);
    SystemCookShape shape;
    shape.callScript = false;
    scene.Build(shape);

    const ObjectHandle offRibbon =
        AddRenderer<PlumeRibbonRendererProperties>(scene, scene.emitterVersion, "OffRibbon");
    scene.At<PlumeRibbonRendererProperties>(offRibbon).enabled = false;
    const ObjectHandle offMesh =
        AddRenderer<PlumeMeshRendererProperties>(scene, scene.emitterVersion, "OffMesh");
    scene.At<PlumeMeshRendererProperties>(offMesh).enabled = false;
    Array<PackageTag> tags = SystemTags(scene);
    CHECK(RibbonTagCount(tags.View()) == 0);
    CHECK(MeshTagCount(tags.View()) == 0);

    (void)AddRenderer<PlumeRibbonRendererProperties>(scene, scene.emitterVersion, "Ribbon");
    (void)AddRenderer<PlumeRibbonRendererProperties>(scene, scene.emitterVersion, "Ribbon2");
    tags = SystemTags(scene);
    CHECK(RibbonTagCount(tags.View()) == 1);
    CHECK(MeshTagCount(tags.View()) == 0);
    CHECK(SpriteTagCount(tags.View()) == 0);

    (void)AddRenderer<PlumeMeshRendererProperties>(scene, scene.emitterVersion, "Mesh");
    tags = SystemTags(scene);
    CHECK(RibbonTagCount(tags.View()) == 1);
    CHECK(MeshTagCount(tags.View()) == 1);
    CHECK(SpriteTagCount(tags.View()) == 0);
    // 메시 정점 입력은 VertexInputType 키로 내지 않는다(그건 메시 에셋 자신의 태그다).
    CHECK(TagValueCount(tags.View(), material::VertexInputTypeTagKey,
                        material::PlumeMeshVertexInputName) == 0);
}

// 시스템 패키지를 태그와 함께 저장하면 렌더러 머티리얼의 유도 목록에 PlumeSprite가 있고, 선언 없는
// 머티리얼도 색인을 주면 정점 입력 판정이 참이다(유도만). 꺼진 Sprite만 있으면 없다.
TEST(PlumeMaterialContract_UsageReachesDerivation) {
    SystemCookScene scene;
    REQUIRE(scene.ready);
    REQUIRE(RegisterMaterialTypes(scene.env.modules));
    SystemCookShape shape;
    shape.callScript = false;
    scene.Build(shape);
    RootRef<Package> materialPackage;
    const AssetId materialId = SystemCookId(ContractMaterialLow);
    const ObjectHandle material =
        scene.NewRepresentative(materialId, TypeIdOf<Material>(), materialPackage);
    const ObjectHandle sprite = AddSprite(scene, scene.emitterVersion, "Sprite");
    REQUIRE(scene.Objects().SetReference(scene.Access(), sprite,
                                         scene.At<PlumeSpriteRendererProperties>(sprite).material,
                                         material));

    Allocator& allocator = scene.env.allocator;
    const auto derive = [&](bool spriteEnabled, Array<String>& derived) noexcept {
        scene.At<PlumeSpriteRendererProperties>(sprite).enabled = spriteEnabled;
        ProjectLayout layout(allocator);
        if (!layout.Initialize(asset_database_test::MemoryRoot, StringView())) {
            return false;
        }

        asset_database_test::MemoryFileSystem files(allocator,
                                                    layout.ContentDirectory(AssetMount::Game));
        AssetIndex index(allocator, layout);
        const Array<PackageTag> tags = SystemTags(scene);
        if (!files.Ready() ||
            !AddPackageFile(scene, files, "Material.rasset", materialPackage.Handle(), {}) ||
            !AddPackageFile(scene, files, "System.rasset", scene.systemPackage.Handle(),
                            tags.View()) ||
            !index.Rebuild(files, PackageReadOptions{}) ||
            !DeriveMaterialVertexInputs(index, materialId, derived)) {
            return false;
        }

        // 선언 없는 머티리얼의 판정은 색인 유도를 따른다.
        auto has =
            PlumeMaterialHasVertexInput(scene.env.names, scene.At<Material>(material), &index,
                                        materialId, material::PlumeSpriteVertexInputName);
        return has && has.Value() == spriteEnabled;
    };

    Array<String> derived(allocator);
    REQUIRE(derive(true, derived));
    REQUIRE(derived.Size() == 1);
    CHECK(derived[0].View() == material::PlumeSpriteVertexInputName);

    derived.Clear();
    REQUIRE(derive(false, derived));
    CHECK(derived.IsEmpty());
}

// PU7e5a(10.21.6절): Ribbon 렌더러 머티리얼은 PlumeRibbon을 유도로 얻고, 켜진 Mesh 렌더러가 있으면
// 시스템이 Hard로 참조하는 머티리얼 모두가 PlumeMesh도 얻는다(MeshVertexInputType은 패키지 단위 —
// 메시 슬롯 머티리얼은 MaterialCook이 메시를 따라간다). Mesh를 끄면 PlumeMesh가 빠진다.
TEST(PlumeMaterialContract_RibbonMeshReachDerivation) {
    SystemCookScene scene;
    REQUIRE(scene.ready);
    REQUIRE(RegisterMaterialTypes(scene.env.modules));
    SystemCookShape shape;
    shape.callScript = false;
    scene.Build(shape);
    RootRef<Package> materialPackage;
    const AssetId materialId = SystemCookId(ContractMaterialLow);
    const ObjectHandle material =
        scene.NewRepresentative(materialId, TypeIdOf<Material>(), materialPackage);
    const ObjectHandle ribbon =
        AddRenderer<PlumeRibbonRendererProperties>(scene, scene.emitterVersion, "Ribbon");
    REQUIRE(scene.Objects().SetReference(scene.Access(), ribbon,
                                         scene.At<PlumeRibbonRendererProperties>(ribbon).material,
                                         material));
    const ObjectHandle mesh =
        AddRenderer<PlumeMeshRendererProperties>(scene, scene.emitterVersion, "Mesh");

    Allocator& allocator = scene.env.allocator;
    const auto derive = [&](bool meshEnabled, Array<String>& derived) noexcept {
        scene.At<PlumeMeshRendererProperties>(mesh).enabled = meshEnabled;
        ProjectLayout layout(allocator);
        if (!layout.Initialize(asset_database_test::MemoryRoot, StringView())) {
            return false;
        }

        asset_database_test::MemoryFileSystem files(allocator,
                                                    layout.ContentDirectory(AssetMount::Game));
        AssetIndex index(allocator, layout);
        const Array<PackageTag> tags = SystemTags(scene);
        return files.Ready() &&
               AddPackageFile(scene, files, "Material.rasset", materialPackage.Handle(), {}) &&
               AddPackageFile(scene, files, "System.rasset", scene.systemPackage.Handle(),
                              tags.View()) &&
               index.Rebuild(files, PackageReadOptions{}) &&
               DeriveMaterialVertexInputs(index, materialId, derived);
    };

    const auto has = [](const Array<String>& derived, StringView name) noexcept {
        for (const String& one : derived) {
            if (one.View() == name) {
                return true;
            }
        }

        return false;
    };

    Array<String> derived(allocator);
    REQUIRE(derive(true, derived));
    CHECK(has(derived, material::PlumeRibbonVertexInputName));
    CHECK(has(derived, material::PlumeMeshVertexInputName));
    CHECK(!has(derived, material::PlumeSpriteVertexInputName));

    derived.Clear();
    REQUIRE(derive(false, derived));
    CHECK(has(derived, material::PlumeRibbonVertexInputName));
    CHECK(!has(derived, material::PlumeMeshVertexInputName));
}

// tags의 key 값 가운데 AssetId로 읽히는 것들이다(태그 순).
Array<AssetId> TagAssets(SystemCookScene& scene, Span<const PackageTag> tags,
                         StringView key) noexcept {
    Array<AssetId> out(scene.env.allocator);
    for (const PackageTag& tag : tags) {
        if (tag.key.View() != key) {
            continue;
        }

        auto id = AssetId::TryParse(tag.value.View());
        Need(id && out.TryPushBack(id.Value()).IsOk(), "tag id was not read");
    }

    return out;
}

usize TagCount(Span<const PackageTag> tags, StringView key) noexcept {
    usize count = 0;
    for (const PackageTag& tag : tags) {
        count += tag.key.View() == key ? 1 : 0;
    }

    return count;
}

bool HasAsset(Span<const AssetId> ids, AssetId id) noexcept {
    for (const AssetId each : ids) {
        if (each == id) {
            return true;
        }
    }

    return false;
}

// PU6d2 쿠킹 제외 태그(10.19.4.2절): 꺼진 렌더러만 쓰던 머티리얼은 PlumeCookOutDisabled와
// PlumeCookOutStatic에, 저장 칸이 거짓인 렌더러만 쓰던 머티리얼은 PlumeCookOutStatic에만 든다. 남는
// 렌더러가 함께 쓰는 머티리얼은 어디에도 없다. 표지 PlumeCookOutVersion=2는 늘 한 번이다. static
// 거짓 Sprite만 남아도 사용 대상 태그는 낸다(보수적 — 프로파일 설정이 거짓이면 남는다).
TEST(PlumeMaterialContract_CookOutTags) {
    SystemCookScene scene;
    REQUIRE(scene.ready);
    REQUIRE(RegisterMaterialTypes(scene.env.modules));
    SystemCookShape shape;
    shape.callScript = false;
    scene.Build(shape);

    // 빼는 렌더러가 없으면 표지만 낸다.
    {
        const Array<PackageTag> tags = SystemTags(scene);
        CHECK(TagCount(tags.View(), PlumeCookOutVersionTagKey) == 1);
        CHECK(TagCount(tags.View(), PlumeCookOutDisabledTagKey) == 0);
        CHECK(TagCount(tags.View(), PlumeCookOutStaticTagKey) == 0);
    }

    RootRef<Package> packages[3];
    ObjectHandle materials[3];
    AssetId ids[3];
    for (usize index = 0; index < 3; ++index) {
        ids[index] = SystemCookId(ContractMaterialLow + 1 + index);
        materials[index] =
            scene.NewRepresentative(ids[index], TypeIdOf<Material>(), packages[index]);
    }

    const auto sprite = [&](StringView name, usize material) noexcept {
        const ObjectHandle made = AddSprite(scene, scene.emitterVersion, name);
        Need(scene.Objects()
                 .SetReference(scene.Access(), made,
                               scene.At<PlumeSpriteRendererProperties>(made).material,
                               materials[material])
                 .IsOk(),
             "material was not set");
        return made;
    };

    // Off(꺼짐) → 0, Hidden(static 거짓) → 1, Shown(켜짐)·HiddenShared(static 거짓) → 2.
    const ObjectHandle off = sprite("Off", 0);
    const ObjectHandle hidden = sprite("Hidden", 1);
    (void)sprite("Shown", 2);
    const ObjectHandle shared = sprite("HiddenShared", 2);
    scene.At<PlumeSpriteRendererProperties>(off).enabled = false;
    for (const ObjectHandle each : {hidden, shared}) {
        PlumeRendererProperties& value = scene.At<PlumeRendererProperties>(each);
        REQUIRE(value.enabledBinding.rootName.TryAssign("Show"));
        value.resolvedStaticEnabled = Optional<bool>(false);
    }

    const Array<PackageTag> tags = SystemTags(scene);
    CHECK(TagCount(tags.View(), PlumeCookOutVersionTagKey) == 1);
    CHECK(SpriteTagCount(tags.View()) == 1);
    const Array<AssetId> disabled = TagAssets(scene, tags.View(), PlumeCookOutDisabledTagKey);
    REQUIRE(disabled.Size() == 1);
    CHECK(disabled[0] == ids[0]);
    const Array<AssetId> statics = TagAssets(scene, tags.View(), PlumeCookOutStaticTagKey);
    CHECK(statics.Size() == 2);
    CHECK(HasAsset(statics.View(), ids[0]));
    CHECK(HasAsset(statics.View(), ids[1]));
    CHECK(!HasAsset(statics.View(), ids[2]));

    // 묶이지 않은 렌더러의 저장 칸은 보지 않는다.
    scene.At<PlumeRendererProperties>(hidden).enabledBinding.rootName.Clear();
    const Array<PackageTag> unbound = SystemTags(scene);
    const Array<AssetId> remaining = TagAssets(scene, unbound.View(), PlumeCookOutStaticTagKey);
    CHECK(remaining.Size() == 1);
    CHECK(HasAsset(remaining.View(), ids[0]));
}

TEST(PlumeMaterialContract_SeparateEmitterNoTag) {
    SystemCookScene scene;
    REQUIRE(scene.ready);
    SystemCookShape shape;
    shape.callScript = false;
    shape.separateEmitter = true;
    scene.Build(shape);
    (void)AddSprite(scene, scene.emitterVersion, "On");

    // 따로 패키지 이미터는 시스템 처리기가 굽지 않으므로 시스템 태그도 내지 않는다.
    CHECK(SpriteTagCount(SystemTags(scene).View()) == 0);

    // 독립 이미터 패키지에는 태그 hook이 없다(PUD443).
    AssetTypeHookTable hooks(scene.env.allocator, scene.env.types);
    Array<AssetTypeHookRegistration> tokens(scene.env.allocator);
    REQUIRE(RegisterPlumeAssetHooks(hooks, tokens));
    AssetTagSink sink(scene.env.allocator);
    REQUIRE(hooks.CollectTags(scene.Objects(), scene.Access(), scene.emitter,
                              TypeIdOf<PlumeEmitter>(), SystemCookId(SystemCookEmitterLow), sink));
    CHECK(SpriteTagCount(sink.Tags()) == 0);
}

TEST(PlumeMaterialContract_MaterialHasVertexInput) {
    SystemCookScene scene;
    REQUIRE(scene.ready);
    Material material(scene.env.allocator);
    const AssetId asset = SystemCookId(0x7702);

    // 선언이 없으면 없다(색인 없음 — 선언만 본다, 색인 유도는 UsageReachesDerivation).
    auto none = PlumeMaterialHasVertexInput(scene.env.names, material, nullptr, asset,
                                            material::PlumeSpriteVertexInputName);
    REQUIRE(none);
    CHECK(!none.Value());

    // 다른 정점 입력만 선언하면 없다.
    REQUIRE(material.usage.vertexInputs.TryPushBack(
        scene.env.Intern(material::StaticMeshVertexInputName)));
    auto other = PlumeMaterialHasVertexInput(scene.env.names, material, nullptr, asset,
                                             material::PlumeSpriteVertexInputName);
    REQUIRE(other);
    CHECK(!other.Value());

    // PlumeSprite를 선언하면 있다.
    REQUIRE(material.usage.vertexInputs.TryPushBack(
        scene.env.Intern(material::PlumeSpriteVertexInputName)));
    auto declared = PlumeMaterialHasVertexInput(scene.env.names, material, nullptr, asset,
                                                material::PlumeSpriteVertexInputName);
    REQUIRE(declared);
    CHECK(declared.Value());
}

} // namespace rocks::plume_material_contract_test

#endif
