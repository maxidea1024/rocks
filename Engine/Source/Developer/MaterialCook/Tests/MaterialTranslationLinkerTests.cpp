#include "MaterialCookProcessorTestSupport.h"

#include <Material/ParameterCollection.generated.h>
#include <Material/ParameterCollection.h>
#include <MaterialCompiler/MaterialIrCollection.h>
#include <MaterialCompiler/MaterialTranslation.h>
#include <MaterialCompiler/MaterialTranslator.h>
#include <MaterialCook/MaterialCookTarget.h>
#include <MaterialCook/MaterialTranslationLinker.h>
#include <MaterialCook/MaterialTranslationPrepared.h>
#include <MaterialSchema/MaterialCollectionSignature.h>
#include <MaterialSchema/Nodes/Parameters/ParameterCollectionValueProperties.generated.h>
#include <MaterialSchema/Nodes/Parameters/ParameterCollectionValueProperties.h>

// 파라미터 표·연결 시험이다(Docs/Design/Ignis 결정 IGD55): 번역 모듈에서 바로 만든 표가 쿠킹
// 결과와 같고(값 비교는 MaterialCook_ProcessorCooksMaterial이 쿠킹 쪽을 본다), 값 충돌·없는
// 참조·부르는 순서 오류를 알린다.
namespace rocks::material_cook_test {

namespace {

// 번역 하나와 그 연결 입력이다.
struct LinkerScene {
    LinkerScene() noexcept
        : catalog(scene.env.allocator, *scene.env.source->Names()), prepared(scene.env.allocator),
          translation(scene.env.allocator), parameters(scene.env.allocator) {
        ready = scene.ready && catalog.Initialize().IsOk();
    }

    bool Translate() noexcept {
        ObjectRegistry& registry = *scene.env.source;
        const ObjectAccessContext access = registry.OwnerAccess();
        const MaterialCookGatherContext gather{&registry, access, &scene.opener, &catalog.Nodes()};
        material::MaterialTranslationTarget target =
            MakeMaterialTranslationTarget(material::MaterialQualityLevel::None, scene.formats[0]);
        target.lightBake = true;
        return prepared.Prepare(gather, catalog, scene.material).IsOk() &&
               material::TranslateMaterial(
                   scene.env.allocator, prepared.Input(catalog, *registry.Names(), nullptr, target),
                   translation)
                   .IsOk() &&
               translation.succeeded;
    }

    MaterialTranslationLinkInputs Inputs() noexcept {
        return prepared.LinkInputs(catalog, asset_test::FixedId(MaterialIdValue));
    }

    MaterialTranslationLinkSource Source() const noexcept {
        MaterialTranslationLinkSource source;
        source.origins = translation.module.ParameterOrigins();
        source.parameters = translation.module.Parameters();
        source.textures = translation.module.Textures();
        source.collections = translation.module.Collections();
        return source;
    }

    // Gloss를 표면 Emissive에 이어 lightBake 번역이 닿게 한다(장면 기본은 PixelDepthOffset이다).
    bool UseGlossAsEmissive() noexcept {
        return asset_test::WithBorrow<Material>(
            *scene.env.source, scene.material, [&](Material& value) noexcept {
                const material::TextureSampleParameter2DProperties sample = Sample();
                return scene.AddNode(value.graph, TripleNodeId, "Material.TextureSampleParameter2D",
                                     &sample) &&
                       scene.AddNode<material::ScalarParameterProperties>(
                           value.graph, DoubleNodeId, "Material.Multiply", nullptr) &&
                       scene.Connect(value.graph, ParameterNodeId, "Result", DoubleNodeId, "A") &&
                       scene.Connect(value.graph, TripleNodeId, "RGB", DoubleNodeId, "B") &&
                       Emissive(value);
            });
    }

    material::TextureSampleParameter2DProperties Sample() noexcept {
        material::TextureSampleParameter2DProperties sample(scene.env.source->ObjectAllocator());
        sample.texture.assetId = asset_test::FixedId(BrickIdValue);
        sample.parameterName = scene.env.source->Names()->TryIntern("Brick").Value();
        sample.parameterId = TextureParameterId;
        return sample;
    }

    // Emissive 간선의 시작을 곱으로 바꾼다.
    bool Emissive(Material& value) noexcept {
        auto result = scene.env.source->Names()->TryIntern("Result");
        if (!result) {
            return false;
        }

        for (nodegraph::GraphEdge& edge : value.graph.graphs[0].edges) {
            if (edge.fromNode == SampleNodeId) {
                edge.fromNode = DoubleNodeId;
                edge.fromPin = result.Value();
                return true;
            }
        }

        return false;
    }

    static constexpr Guid TextureParameterId{0x67, 9};

    ProcessorScene scene;
    MaterialCookCatalog catalog;
    MaterialTranslationPrepared prepared;
    material::MaterialTranslation translation;
    Array<material::MaterialParameterInfo> parameters;
    bool ready = false;
};

} // namespace

// 번역 모듈의 표와 연결: Scalar(Gloss)·텍스처 파라미터가 키 순으로 표에 있고, IR 번호가 표 번호로,
// 텍스처 slot이 참조 번호로 이어진다.
TEST(MaterialCook_LinkerLinksTranslationModule) {
    LinkerScene linked;
    REQUIRE(linked.ready);
    REQUIRE(linked.UseGlossAsEmissive() && linked.Translate());
    const MaterialTranslationLinkSource source = linked.Source();
    REQUIRE(source.parameters.Size() == 1 && source.textures.Size() == 1);

    MaterialTranslationLinker linker(linked.scene.env.allocator, linked.Inputs());
    NamePool& names = *linked.scene.env.source->Names();
    // Finish 전에는 잇지 못한다.
    CHECK(linker.Link(source).Error() == ErrorCode::InvalidArgument);
    REQUIRE(linker.AddOrigins(source.origins));
    auto conflict = linker.Finish(names, linked.parameters);
    REQUIRE(conflict);
    CHECK(!conflict.Value());
    CHECK(material::ValidateMaterialParameterTable(linked.parameters.View()));
    REQUIRE(linked.parameters.Size() == 2);

    auto links = linker.Link(source);
    REQUIRE(links);
    REQUIRE(links.Value().parameters.Size() == 1);
    REQUIRE(links.Value().parameters[0] < linked.parameters.Size());
    const material::MaterialParameterInfo& gloss = linked.parameters[links.Value().parameters[0]];
    CHECK(gloss.key.parameterId == GlossId);
    CHECK(gloss.key.ownerAssetId == asset_test::FixedId(MaterialIdValue));
    CHECK(gloss.defaults[0] == static_cast<double>(GlossDefault));

    REQUIRE(links.Value().textures.Size() == 1 && links.Value().textureParameters.Size() == 1);
    CHECK(links.Value().textures[0] == 0);
    REQUIRE(links.Value().textureParameters[0] < linked.parameters.Size());
    const material::MaterialParameterInfo& brick =
        linked.parameters[links.Value().textureParameters[0]];
    CHECK(brick.key.parameterId == LinkerScene::TextureParameterId);
    CHECK(brick.texture == 0);
    CHECK(links.Value().collections.IsEmpty());
    CHECK(links.Value().subsurfaceProfiles.IsEmpty());

    // 끝낸 뒤 더하거나 다시 끝내지 못한다. 출처 없는 연결은 실패한다.
    CHECK(linker.AddOrigins(source.origins).Error() == ErrorCode::InvalidArgument);
    CHECK(linker.Finish(names, linked.parameters).Error() == ErrorCode::InvalidArgument);
    MaterialTranslationLinkSource broken = source;
    broken.origins = {};
    CHECK(linker.Link(broken).Error() == ErrorCode::InvalidArgument);
}

// 컬렉션마다 번호와 번역이 쓴 배치의 서명이 나란히 나온다. 번역 뒤에 배치가 달라졌으면 잇지 않는다.
TEST(MaterialCook_LinkerSignsCollectionLayouts) {
    constexpr uint64 CollectionIdValue = 0x9b1;
    constexpr usize CollectionPackage = 2;
    constexpr Guid FogId{0x73, 1};
    LinkerScene linked;
    REQUIRE(linked.ready);
    ProcessorScene& scene = linked.scene;
    const ObjectHandle collection =
        scene.MakeAsset<ParameterCollection>(CollectionIdValue, CollectionPackage);
    REQUIRE(!collection.IsNull());
    REQUIRE(asset_test::WithBorrow<ParameterCollection>(
        *scene.env.source, collection, [&](ParameterCollection& value) noexcept {
            material::ScalarCollectionParameter fog;
            fog.id = FogId;
            return value.scalars.TryPushBack(fog).IsOk();
        }));
    REQUIRE(asset_test::WithBorrow<Material>(
        *scene.env.source, scene.material, [&](Material& value) noexcept {
            material::ParameterCollectionValueProperties fog;
            fog.collection.assetId = asset_test::FixedId(CollectionIdValue);
            fog.parameterId = FogId;
            return scene.AddNode(value.graph, Guid{0x20, 9}, "Material.ParameterCollectionValue",
                                 &fog);
        }));
    REQUIRE(scene.Sync() && linked.Translate());

    MaterialTranslationLinker linker(scene.env.allocator, linked.Inputs());
    REQUIRE(linker.AddOrigins(linked.Source().origins));
    REQUIRE(linker.Finish(*scene.env.source->Names(), linked.parameters));
    material::IrCollection used;
    used.asset = asset_test::FixedId(CollectionIdValue).value;
    used.vectors = 1;
    MaterialTranslationLinkSource source = linked.Source();
    source.collections = Span<const material::IrCollection>(&used, 1);
    auto links = linker.Link(source);
    REQUIRE(links);
    REQUIRE(links.Value().collections.Size() == 1 && links.Value().collectionLayouts.Size() == 1);
    CHECK(links.Value().collections[0] == 0);
    const material::MaterialCollectionEntry entry{FogId, 0, 0};
    CHECK(links.Value().collectionLayouts[0] ==
          material::MaterialCollectionSignature(
              Span<const material::MaterialCollectionEntry>(&entry, 1), 1));

    used.vectors = 2;
    CHECK(linker.Link(source).Error() == ErrorCode::InvalidArgument);
}

// 같은 키의 기본값이 다르면 Finish가 충돌을 알리고 잇지 않는다. 참조 표에 텍스처가 없거나 입력이
// 비면 실패한다.
TEST(MaterialCook_LinkerFailures) {
    LinkerScene linked;
    REQUIRE(linked.ready);
    REQUIRE(linked.UseGlossAsEmissive());
    NamePool& names = *linked.scene.env.source->Names();
    MaterialTranslationLinker empty(linked.scene.env.allocator, MaterialTranslationLinkInputs{});
    CHECK(empty.Finish(names, linked.parameters).Error() == ErrorCode::InvalidArgument);

    REQUIRE(linked.Translate());
    const MaterialReferenceTables noTextures(linked.scene.env.allocator);
    MaterialTranslationLinkInputs withoutTextures = linked.Inputs();
    withoutTextures.references = &noTextures;
    MaterialTranslationLinker missing(linked.scene.env.allocator, withoutTextures);
    REQUIRE(missing.AddOrigins(linked.Source().origins));
    CHECK(missing.Finish(names, linked.parameters).Error() == ErrorCode::InvalidArgument);

    // 같은 키의 두 번째 Gloss(값이 다르다)다.
    LinkerScene twice;
    REQUIRE(twice.ready);
    REQUIRE(twice.UseGlossAsEmissive());
    REQUIRE(asset_test::WithBorrow<Material>(
        *twice.scene.env.source, twice.scene.material, [&](Material& value) noexcept {
            const material::ScalarParameterProperties other = twice.scene.Gloss(OtherDefault);
            return twice.scene.AddNode(value.graph, DuplicateNodeId, "Material.ScalarParameter",
                                       &other);
        }));
    REQUIRE(twice.Translate());
    MaterialTranslationLinker conflicting(twice.scene.env.allocator, twice.Inputs());
    REQUIRE(conflicting.AddOrigins(twice.Source().origins));
    auto conflict = conflicting.Finish(*twice.scene.env.source->Names(), twice.parameters);
    REQUIRE(conflict);
    CHECK(conflict.Value());
    CHECK(twice.parameters.IsEmpty());
    CHECK(conflicting.Link(twice.Source()).Error() == ErrorCode::InvalidArgument);
}

} // namespace rocks::material_cook_test
