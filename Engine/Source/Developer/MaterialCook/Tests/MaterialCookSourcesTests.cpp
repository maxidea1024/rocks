#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/Tests/AssetTestSupport.h>
#include <Base/Compiler.h>
#include <Core/Memory/SystemAllocator.h>
#include <CurveAssets/ColorCurveAsset.generated.h>
#include <CurveAssets/ColorCurveAsset.h>
#include <CurveAtlas/ColorCurveAtlas.generated.h>
#include <CurveAtlas/ColorCurveAtlas.h>
#include <CurveAtlas/CurveAtlasModule.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <Material/MaterialAggregate.generated.h>
#include <Material/MaterialAggregate.h>
#include <Material/MaterialAggregateAttribute.generated.h>
#include <Material/MaterialFunction.generated.h>
#include <Material/MaterialFunction.h>
#include <Material/MaterialFunctionBase.generated.h>
#include <Material/MaterialFunctionInstance.generated.h>
#include <Material/MaterialFunctionInstance.h>
#include <Material/MaterialModule.h>
#include <Material/ParameterCollection.generated.h>
#include <Material/ParameterCollection.h>
#include <MaterialCook/MaterialCookCatalog.h>
#include <MaterialCook/MaterialCookSources.h>
#include <MaterialCook/MaterialReferenceSync.h>
#include <MaterialCook/MaterialTranslationKey.h>
#include <MaterialSchema/MaterialNodeLibrary.h>
#include <MaterialSchema/Nodes/Color/ColorRampProperties.generated.h>
#include <MaterialSchema/Nodes/Color/ColorRampProperties.h>
#include <MaterialSchema/Nodes/Functions/FunctionCallProperties.generated.h>
#include <MaterialSchema/Nodes/Functions/FunctionCallProperties.h>
#include <MaterialSchema/Nodes/MaterialAttributes/AggregateProperties.generated.h>
#include <MaterialSchema/Nodes/MaterialAttributes/AggregateProperties.h>
#include <MaterialSchema/Nodes/Parameters/CurveAtlasRowParameterProperties.generated.h>
#include <MaterialSchema/Nodes/Parameters/CurveAtlasRowParameterProperties.h>
#include <MaterialSchema/Nodes/Parameters/ParameterCollectionValueProperties.generated.h>
#include <MaterialSchema/Nodes/Parameters/ParameterCollectionValueProperties.h>
#include <MaterialSchema/Nodes/Parameters/ScalarParameterProperties.generated.h>
#include <MaterialSchema/Nodes/Parameters/ScalarParameterProperties.h>
#include <MaterialSchema/Nodes/Texture/SparseVolumeTextureObjectProperties.generated.h>
#include <MaterialSchema/Nodes/Texture/SparseVolumeTextureObjectProperties.h>
#include <MaterialSchema/Nodes/Texture/SparseVolumeTextureSampleParameterProperties.generated.h>
#include <MaterialSchema/Nodes/Texture/SparseVolumeTextureSampleParameterProperties.h>
#include <MaterialSchema/Nodes/Texture/TextureObjectProperties.generated.h>
#include <MaterialSchema/Nodes/Texture/TextureObjectParameterProperties.generated.h>
#include <MaterialSchema/Nodes/Texture/TextureObjectParameterProperties.h>
#include <MaterialSchema/Nodes/Texture/TextureObjectProperties.h>
#include <MaterialSchema/Nodes/Texture/TextureSampleParameter2DProperties.generated.h>
#include <MaterialSchema/Nodes/Texture/TextureSampleParameter2DProperties.h>
#include <MaterialSchema/Nodes/Texture/TextureSampleProperties.generated.h>
#include <MaterialSchema/Nodes/Texture/TextureSampleProperties.h>
#include <MaterialSchema/Nodes/VirtualTexture/RuntimeVirtualTextureSampleParameterProperties.generated.h>
#include <MaterialSchema/Nodes/VirtualTexture/RuntimeVirtualTextureSampleParameterProperties.h>
#include <MaterialSchema/Nodes/VirtualTexture/RuntimeVirtualTextureSampleProperties.generated.h>
#include <MaterialSchema/Nodes/VirtualTexture/RuntimeVirtualTextureSampleProperties.h>
#include <ObjectSerialization/StructRecord.h>
#include <Texture/SparseVolumeTexture.generated.h>
#include <Texture/SparseVolumeTexture.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>
#include <VirtualTextureTypes/RuntimeVirtualTexture.generated.h>
#include <VirtualTextureTypes/RuntimeVirtualTexture.h>

// 번역 입력 모으기·참조 동기화 시험이다(Docs/Design/MaterialSystem 12.8절 MS3c): 머티리얼 그래프 →
// 함수 그래프의 참조 닫힘을 의존 열기로 열어 함수 snapshot·색 커브·atlas 행·텍스처 사실(종류·주소
// 모드)·컬렉션 layout(UE base 배치)을 모으고, 참조가 (역할, AssetId) 순인지, 참조 동기화가 Hard
// 필드를 채우고 두 번째는 바꾸지 않는지, 대조가 빠진 텍스처를 찾는지 본다. 경계: opener 없음은
// InvalidArgument, 함수 순환(F1 ↔ F2)은 끝나고, 텍스처 역할이 머티리얼을 가리키면 object null이다.
// 실제 소스 키: 함수 그래프·커브·텍스처 사실·컬렉션 layout이 바뀌면 키가 바뀌고, 텍스처 파라미터
// 기본값을 사실이 같은 다른 텍스처로 바꾸면 같고, 파라미터가 아닌 텍스처 참조는 바뀐다(AssetId).
using namespace rocks;
namespace material_cook_sources_tests_file {

namespace {

constexpr uint64 MaterialIdValue = 0x9a0;
constexpr uint64 FunctionIdValue = 0x9a1;
constexpr uint64 BrickIdValue = 0x9a2;
constexpr uint64 SkyIdValue = 0x9a3;
constexpr uint64 CurveIdValue = 0x9a4;
constexpr uint64 AtlasIdValue = 0x9a5;
constexpr uint64 BaseCollectionIdValue = 0x9a6;
constexpr uint64 CollectionIdValue = 0x9a7;
// 자식 컬렉션 scalar 수다(float4 둘 — 4 + 1).
constexpr usize ChildScalars = 5;
// 큐브 텍스처의 패키지 없는 id다(열기가 실패한다 — 없는 에셋).
constexpr uint64 MissingIdValue = 0x9af;
// 경계·키 시험의 에셋 id다.
constexpr uint64 EdgeMaterialIdValue = 0x9b0;
constexpr uint64 FirstFunctionIdValue = 0x9b1;
constexpr uint64 SecondFunctionIdValue = 0x9b2;
constexpr uint64 BrickTwinIdValue = 0x9b3;
// 사용자 aggregate 시험의 에셋 id다(바깥 → 안 → 바깥 순환, 머티리얼).
constexpr uint64 AggregateMaterialIdValue = 0x9c0;
constexpr uint64 OuterAggregateIdValue = 0x9c1;
constexpr uint64 InnerAggregateIdValue = 0x9c2;
// 등록되지 않은 노드 시험의 에셋 id와 노드 종류다.
constexpr uint64 UnknownMaterialIdValue = 0x9d0;
constexpr uint64 UnknownFunctionIdValue = 0x9d1;
constexpr StringView TextureLayerNodeType = "Test.TextureLayer";
constexpr Guid SkyNodeId{0x50, 2};
// 텍스처 파라미터 노드 id다(기본 텍스처를 바꿔 본다).
constexpr Guid TextureParameterNodeId{0x40, 3};

// 시험용 의존 열기다(AssetId → 패키지 handle — 없으면 NotFound).
class TestOpener final : public CookDependencyOpener {
public:
    explicit TestOpener(Allocator& allocator) noexcept : ids_(allocator), packages_(allocator) {
    }

    bool Add(AssetId id, ObjectHandle package) noexcept {
        return ids_.TryPushBack(id).IsOk() && packages_.TryPushBack(package).IsOk();
    }

    Result<ObjectHandle> Open(AssetId id, AssetDiagnostic* failure) noexcept override {
        for (usize index = 0; index < ids_.Size(); ++index) {
            if (ids_[index] == id) {
                ++opens;
                return Result<ObjectHandle>::Success(packages_[index]);
            }
        }

        if (failure != nullptr) {
            failure->code = AssetDiagnosticCode::None;
        }

        return Result<ObjectHandle>::Failure(ErrorCode::NotFound);
    }

    usize opens = 0;

private:
    Array<AssetId> ids_;
    Array<ObjectHandle> packages_;
};

template <class T>
TypeId TypeOf() noexcept {
    return GeneratedType<T>::Id();
}

template <typename T>
ObjectHandle MakeAsset(asset_test::AssetEnv& env, uint64 id, RootRef<Package>& package,
                       TestOpener& opener) noexcept {
    ObjectRegistry& source = *env.source;
    auto made =
        NewPackage(source, source.OwnerAccess(), asset_test::FixedId(id), PackageKind::Editor);
    if (!made) {
        return ObjectHandle{};
    }

    package = Move(made.Value());
    if (!opener.Add(asset_test::FixedId(id), package.Handle())) {
        return ObjectHandle{};
    }

    return asset_test::Make<T>(source, TypeOf<T>(), package.Handle(), "");
}

template <typename Properties>
bool SaveProperties(asset_test::AssetEnv& env, const Properties& properties,
                    Array<uint8>& out) noexcept {
    ObjectRegistry& source = *env.source;
    auto lease = env.types.AcquireValueType(GeneratedType<Properties>::Id(), TypeKind::Struct);
    if (!lease) {
        return false;
    }

    auto saved =
        SaveStructRecord(env.allocator, source, source.OwnerAccess(), lease.Value(), &properties);
    out.Clear();
    return saved && out.TryAppend(saved.Value().View()).IsOk();
}

template <typename Properties>
bool AddNode(asset_test::AssetEnv& env, nodegraph::GraphDocument& document, Guid id,
             StringView type, const Properties& properties) noexcept {
    ObjectRegistry& source = *env.source;
    Array<uint8> saved(env.allocator);
    auto name = source.Names()->TryIntern(type);
    if (!SaveProperties(env, properties, saved) || !name) {
        return false;
    }

    if (document.graphs.IsEmpty()) {
        nodegraph::Graph main(source.ObjectAllocator());
        main.id = Guid{0x10, 1};
        document.mainGraph = main.id;
        if (!document.graphs.TryPushBack(Move(main))) {
            return false;
        }
    }

    nodegraph::GraphNode node(source.ObjectAllocator());
    node.id = id;
    node.type = name.Value();
    node.typeSchemaVersion = 1;
    return node.properties.bytes.TryAppend(saved.View()).IsOk() &&
           document.graphs[0].nodes.TryPushBack(Move(node)).IsOk();
}

// 노드 id의 속성을 바꿔 쓴다.
template <typename Properties>
bool SetNode(asset_test::AssetEnv& env, nodegraph::GraphDocument& document, Guid id,
             const Properties& properties) noexcept {
    for (nodegraph::GraphNode& node : document.graphs[0].nodes) {
        if (node.id == id) {
            return SaveProperties(env, properties, node.properties.bytes);
        }
    }

    return false;
}

// 텍스처 객체 파라미터 속성이다(기본 텍스처만 다르게).
material::TextureObjectParameterProperties TextureParameter(asset_test::AssetEnv& env,
                                                            uint64 texture) noexcept {
    ObjectRegistry& source = *env.source;
    material::TextureObjectParameterProperties properties(source.ObjectAllocator());
    properties.texture.assetId = asset_test::FixedId(texture);
    properties.parameterName = source.Names()->TryIntern("Albedo").Value();
    properties.parameterId = Guid{0x74, 1};
    return properties;
}

} // namespace

#if ROCKS_WITH_EDITOR_DATA
TEST(MaterialCook_GatherAndSyncReferences) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready());
    REQUIRE(RegisterMaterialTypes(env.modules));
    REQUIRE(RegisterCurveAtlasTypes(env.modules));
    ObjectRegistry& source = *env.source;
    const ObjectAccessContext access = source.OwnerAccess();
    TestOpener opener(env.allocator);

    RootRef<Package> packages[8];
    const ObjectHandle material = MakeAsset<Material>(env, MaterialIdValue, packages[0], opener);
    const ObjectHandle function =
        MakeAsset<MaterialFunction>(env, FunctionIdValue, packages[1], opener);
    const ObjectHandle brick = MakeAsset<Texture2D>(env, BrickIdValue, packages[2], opener);
    const ObjectHandle sky = MakeAsset<TextureCube>(env, SkyIdValue, packages[3], opener);
    const ObjectHandle curve = MakeAsset<ColorCurveAsset>(env, CurveIdValue, packages[4], opener);
    const ObjectHandle atlas = MakeAsset<ColorCurveAtlas>(env, AtlasIdValue, packages[5], opener);
    const ObjectHandle base =
        MakeAsset<ParameterCollection>(env, BaseCollectionIdValue, packages[6], opener);
    const ObjectHandle collection =
        MakeAsset<ParameterCollection>(env, CollectionIdValue, packages[7], opener);
    REQUIRE(!material.IsNull() && !function.IsNull() && !brick.IsNull() && !sky.IsNull() &&
            !curve.IsNull() && !atlas.IsNull() && !base.IsNull() && !collection.IsNull());

    REQUIRE(asset_test::WithBorrow<Texture2D>(source, brick, [&](Texture2D& value) noexcept {
        value.addressX = TextureAddress::Clamp;
        value.addressY = TextureAddress::Mirror;
        value.srgb = 0;
        return true;
    }));
    REQUIRE(asset_test::WithBorrow<ColorCurveAsset>(
        source, curve, [&](ColorCurveAsset& value) noexcept {
            return value.r.TryAddKey(0.0f, 0.25f).IsOk() && value.r.TryAddKey(1.0f, 0.75f).IsOk();
        }));
    REQUIRE(asset_test::WithBorrow<ColorCurveAtlas>(
        source, atlas, [&](ColorCurveAtlas& value) noexcept {
            return source.AddReference(access, atlas, value.curves, ObjectHandle{}).IsOk() &&
                   source.AddReference(access, atlas, value.curves, curve).IsOk();
        }));
    REQUIRE(asset_test::WithBorrow<ParameterCollection>(
        source, base, [&](ParameterCollection& value) noexcept {
            material::VectorCollectionParameter tint;
            tint.id = Guid{0x72, 1};
            return value.vectors.TryPushBack(tint).IsOk();
        }));
    REQUIRE(asset_test::WithBorrow<ParameterCollection>(
        source, collection, [&](ParameterCollection& value) noexcept {
            for (usize index = 0; index < ChildScalars; ++index) {
                material::ScalarCollectionParameter scalar;
                scalar.id = Guid{0x73, index};
                scalar.defaultValue = static_cast<float>(index + 1);
                if (!value.scalars.TryPushBack(scalar)) {
                    return false;
                }
            }

            return source.SetReference(access, collection, value.base, base).IsOk();
        }));

    REQUIRE(asset_test::WithBorrow<MaterialFunction>(
        source, function, [&](MaterialFunction& value) noexcept {
            material::ColorRampProperties ramp;
            ramp.colorCurve.assetId = asset_test::FixedId(CurveIdValue);
            material::TextureObjectProperties cube;
            cube.texture.assetId = asset_test::FixedId(SkyIdValue);
            material::TextureObjectProperties missing;
            missing.texture.assetId = asset_test::FixedId(MissingIdValue);
            value.graph.domain = source.Names()->TryIntern("MaterialFunction").Value();
            return AddNode(env, value.graph, Guid{0x30, 1}, "Material.ColorRamp", ramp) &&
                   AddNode(env, value.graph, Guid{0x30, 2}, "Material.TextureObject", cube) &&
                   AddNode(env, value.graph, Guid{0x30, 3}, "Material.TextureObject", missing);
        }));
    REQUIRE(asset_test::WithBorrow<Material>(source, material, [&](Material& value) noexcept {
        material::FunctionCallProperties call(source.ObjectAllocator());
        call.materialFunction.assetId = asset_test::FixedId(FunctionIdValue);
        material::TextureSampleProperties sample(source.ObjectAllocator());
        sample.texture.assetId = asset_test::FixedId(BrickIdValue);
        material::CurveAtlasRowParameterProperties row;
        row.curve.assetId = asset_test::FixedId(CurveIdValue);
        row.atlas.assetId = asset_test::FixedId(AtlasIdValue);
        material::ParameterCollectionValueProperties fog;
        fog.collection.assetId = asset_test::FixedId(CollectionIdValue);
        value.graph.domain = source.Names()->TryIntern("Material").Value();
        return AddNode(env, value.graph, Guid{0x20, 1}, "Material.FunctionCall", call) &&
               AddNode(env, value.graph, Guid{0x20, 2}, "Material.TextureSample", sample) &&
               AddNode(env, value.graph, Guid{0x20, 3}, "Material.CurveAtlasRowParameter", row) &&
               AddNode(env, value.graph, Guid{0x20, 4}, "Material.ParameterCollectionValue", fog);
    }));

    auto nodes = material::MaterialNodeLibrary::Get().Current();
    REQUIRE(nodes);
    const MaterialCookGatherContext gather{&source, access, &opener, nodes.Value().Get()};
    MaterialCookSources sources(env.allocator);
    REQUIRE(asset_test::WithBorrow<Material>(source, material, [&](Material& value) noexcept {
        return sources.Gather(gather, value.graph).IsOk();
    }));

    // 함수 snapshot(다른 함수·머티리얼은 없다), 색 커브, atlas 행(null 행 포함 — RowOf 순서).
    const material::MaterialGraphSnapshot* functionSnapshot =
        sources.FindFunction(asset_test::FixedId(FunctionIdValue).value);
    REQUIRE(functionSnapshot != nullptr);
    REQUIRE(functionSnapshot->document != nullptr);
    CHECK(functionSnapshot->document->graphs.Size() == 1);
    CHECK(sources.FindMaterial(asset_test::FixedId(FunctionIdValue).value) == nullptr);
    const material::MaterialColorCurveSnapshot* curveSnapshot =
        sources.FindColorCurve(asset_test::FixedId(CurveIdValue).value);
    REQUIRE(curveSnapshot != nullptr);
    REQUIRE(curveSnapshot->r != nullptr);
    CHECK(curveSnapshot->r->KeyCount() == 2);
    const material::MaterialCurveAtlasSnapshot* atlasSnapshot =
        sources.FindCurveAtlas(asset_test::FixedId(AtlasIdValue).value);
    REQUIRE(atlasSnapshot != nullptr);
    REQUIRE(atlasSnapshot->curves.Size() == 2);
    CHECK(atlasSnapshot->curves[0] == Guid{});
    CHECK(atlasSnapshot->curves[1] == asset_test::FixedId(CurveIdValue).value);

    // 텍스처 사실: 2D(주소 모드·sRGB), 큐브, atlas(2D) — AssetId 순. 없는 텍스처는 빠진다.
    REQUIRE(sources.Textures().Size() == 3);
    const material::MaterialTextureFacts& brickFacts = sources.Textures()[0];
    CHECK(brickFacts.asset == asset_test::FixedId(BrickIdValue).value);
    CHECK(brickFacts.kind == material::IrTextureKind::Texture2D);
    CHECK(brickFacts.address[0] == TextureAddress::Clamp);
    CHECK(brickFacts.address[1] == TextureAddress::Mirror);
    CHECK(!brickFacts.srgb);
    CHECK(sources.Textures()[1].kind == material::IrTextureKind::TextureCube);
    CHECK(sources.Textures()[2].asset == asset_test::FixedId(AtlasIdValue).value);
    CHECK(sources.Textures()[2].kind == material::IrTextureKind::Texture2D);

    // 컬렉션 layout(UE GetParameterIndex): base vector가 0, 자식 scalar 다섯이 1–2, 모두 3칸이다.
    REQUIRE(sources.Collections().Size() == 1);
    const material::MaterialCollectionLayout& layout = sources.Collections()[0];
    CHECK(layout.asset == asset_test::FixedId(CollectionIdValue).value);
    CHECK(layout.vectors == 3);
    REQUIRE(layout.entries.Size() == 1 + ChildScalars);
    CHECK(layout.entries[0].parameterId == (Guid{0x72, 1}));
    CHECK(layout.entries[0].vector == 0);
    CHECK(layout.entries[0].component == material::MaterialCollectionWholeVector);
    CHECK(layout.entries[1].vector == 1);
    CHECK(layout.entries[1].component == 0);
    CHECK(layout.entries[ChildScalars].vector == 2);
    CHECK(layout.entries[ChildScalars].component == 0);
    // 미리보기가 쓰는 기본값은 같은 자리에 있다.
    const Span<const Vec4> values = sources.CollectionValues(layout.asset);
    REQUIRE(values.Size() == layout.vectors);
    CHECK(values[1] == Vec4(1.0f, 2.0f, 3.0f, 4.0f) && values[2].x == 5.0f);
    CHECK(sources.CollectionValues(Guid{0x72, 9}).IsEmpty());

    // 참조는 (역할, AssetId) 순이고 없는 텍스처는 object null이다.
    const Span<const MaterialCookReference> references = sources.References();
    for (usize index = 1; index < references.Size(); ++index) {
        const MaterialCookReference& left = references[index - 1];
        const MaterialCookReference& right = references[index];
        CHECK(static_cast<uint8>(left.role) < static_cast<uint8>(right.role) ||
              (left.role == right.role && GuidLess(left.asset.value, right.asset.value)));
    }

    bool missingSeen = false;
    for (const MaterialCookReference& reference : references) {
        if (reference.asset == asset_test::FixedId(MissingIdValue)) {
            missingSeen = true;
            CHECK(reference.object.IsNull());
        }
    }

    CHECK(missingSeen);

    // 참조 동기화: 텍스처 셋(벽돌·하늘·atlas)·컬렉션 하나, 두 번째는 바뀌지 않는다.
    bool changed = false;
    REQUIRE(SyncMaterialReferences(gather, material, changed));
    CHECK(changed);
    REQUIRE(SyncMaterialReferences(gather, material, changed));
    CHECK(!changed);
    REQUIRE(asset_test::WithBorrow<Material>(source, material, [&](Material& value) noexcept {
        return value.referencedTextures.Size() == 3 && value.referencedTextures[0] == brick &&
               value.parameterCollections.Size() == 1 &&
               value.parameterCollections[0] == collection;
    }));

    // 저장된 필드를 지워도 같은 표를 다시 만든다. 모은 결과를 주면 다시 모으지 않는다.
    REQUIRE(asset_test::WithBorrow<Material>(source, material, [&](Material& value) noexcept {
        return source.ClearReferences(access, material, value.referencedTextures).IsOk();
    }));
    const MaterialCookSources* const gatheredCases[] = {nullptr, &sources};
    for (const MaterialCookSources* gathered : gatheredCases) {
        MaterialCookReferenceTables tables(env.allocator);
        REQUIRE(CollectMaterialReferenceTables(gather, material, gathered, tables));
        REQUIRE(tables.all.textures.Size() == 3 && tables.own.textures.Size() == 3);
        CHECK(tables.all.textures[0] == brick && tables.own.textures[0] == brick);
        REQUIRE(tables.all.collections.Size() == 1);
        CHECK(tables.all.collections[0] == collection);
    }

    // 맞바꾸기는 두 번 하면 되돌아온다.
    MaterialCookReferenceTables tables(env.allocator);
    REQUIRE(CollectMaterialReferenceTables(gather, material, nullptr, tables));
    REQUIRE(ExchangeMaterialReferences(gather, material, tables.own, changed));
    CHECK(changed);
    CHECK(tables.own.textures.IsEmpty() && tables.own.collections.Size() == 1);
    REQUIRE(asset_test::WithBorrow<Material>(source, material, [&](Material& value) noexcept {
        return value.referencedTextures.Size() == 3;
    }));
    REQUIRE(ExchangeMaterialReferences(gather, material, tables.own, changed));
    CHECK(changed && tables.own.textures.Size() == 3);
    REQUIRE(asset_test::WithBorrow<Material>(source, material, [&](Material& value) noexcept {
        return value.referencedTextures.IsEmpty() && value.parameterCollections.Size() == 1;
    }));

    CHECK(CollectMaterialReferenceTables(gather, ObjectHandle{}, nullptr, tables).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(CollectMaterialReferenceTables(gather, brick, nullptr, tables).Error() ==
          ErrorCode::TypeMismatch);
    CHECK(ExchangeMaterialReferences(gather, brick, tables.own, changed).Error() ==
          ErrorCode::TypeMismatch);
}

// 등록되지 않은 종류의 노드가 있으면 참조를 더하기만 한다(지형 14.6.1절 "모듈이 없을 때"): 그
// 노드가 쓰던 텍스처가 남고, 등록한 뒤 다시 맞추면 정확한 목록이 된다. 함수 안의 노드도 같다.
// 재경유 노드("Graph." 종류)는 등록되지 않은 노드로 보지 않는다.
TEST(MaterialCook_SyncKeepsReferencesOfUnknownNodes) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready());
    REQUIRE(RegisterMaterialTypes(env.modules));
    ObjectRegistry& source = *env.source;
    const ObjectAccessContext access = source.OwnerAccess();
    TestOpener opener(env.allocator);
    RootRef<Package> packages[5];
    const ObjectHandle material =
        MakeAsset<Material>(env, UnknownMaterialIdValue, packages[0], opener);
    const ObjectHandle function =
        MakeAsset<MaterialFunction>(env, UnknownFunctionIdValue, packages[1], opener);
    const ObjectHandle brick = MakeAsset<Texture2D>(env, BrickIdValue, packages[2], opener);
    const ObjectHandle sky = MakeAsset<Texture2D>(env, SkyIdValue, packages[3], opener);
    const ObjectHandle twin = MakeAsset<Texture2D>(env, BrickTwinIdValue, packages[4], opener);
    REQUIRE(!material.IsNull() && !function.IsNull() && !brick.IsNull() && !sky.IsNull() &&
            !twin.IsNull());

    const auto layerOf = [&](uint64 texture) noexcept {
        material::TextureSampleProperties layer(source.ObjectAllocator());
        layer.texture.assetId = asset_test::FixedId(texture);
        return layer;
    };
    const auto objectOf = [](uint64 texture) noexcept {
        material::TextureObjectProperties object;
        object.texture.assetId = asset_test::FixedId(texture);
        return object;
    };
    // 등록할 노드(벽돌), 텍스처 객체(하늘), 재경유.
    REQUIRE(asset_test::WithBorrow<Material>(source, material, [&](Material& value) noexcept {
        value.graph.domain = source.Names()->TryIntern("Material").Value();
        return AddNode(env, value.graph, Guid{0x50, 1}, TextureLayerNodeType,
                       layerOf(BrickIdValue)) &&
               AddNode(env, value.graph, SkyNodeId, "Material.TextureObject",
                       objectOf(SkyIdValue)) &&
               AddNode(env, value.graph, Guid{0x50, 3}, "Graph.Reroute", objectOf(MissingIdValue));
    }));

    const material::MaterialAssetReferenceField fields[] = {
        {"texture", material::MaterialAssetReferenceRole::Texture}};
    const material::MaterialNodeDefinition definitions[] = {
        material::MaterialNode(TextureLayerNodeType)
            .Properties(&GeneratedType<material::TextureSampleProperties>::Schema)
            .AssetReferences(fields)
            .Menu("Texture Layer", "Test", "", "A test node.")};
    const Span<const material::MaterialNodeDefinition> lists[] = {definitions};
    material::MaterialNodeLibrary& library = material::MaterialNodeLibrary::Get();
    const auto registerLayer = [&]() noexcept {
        return library.Register(
            material::MaterialNodeGroup{"SyncUnknownNodes", lists, {}, nullptr, {}});
    };
    // 지금 등록으로 맞춘다.
    const auto sync = [&](bool& changed) noexcept {
        auto nodes = library.Current();
        if (!nodes) {
            return false;
        }

        const MaterialCookGatherContext gather{&source, access, &opener, nodes.Value().Get()};
        return SyncMaterialReferences(gather, material, changed).IsOk();
    };
    const auto texturesAre = [&](Span<const ObjectHandle> expected) noexcept {
        return asset_test::WithBorrow<Material>(source, material, [&](Material& value) noexcept {
            bool same = value.referencedTextures.Size() == expected.Size();
            for (usize index = 0; same && index < expected.Size(); ++index) {
                same = value.referencedTextures[index] == expected[index];
            }

            return same;
        });
    };

    bool changed = false;
    const ObjectHandle both[] = {brick, sky};
    {
        auto registered = registerLayer();
        REQUIRE(registered);
        REQUIRE(sync(changed));
        CHECK(changed);
        CHECK(texturesAre(both));
    }

    // 모듈이 없다: 벽돌이 남는다.
    REQUIRE(sync(changed));
    CHECK(!changed);
    CHECK(texturesAre(both));

    // 아는 노드의 텍스처를 바꾸면 새것이 끝에 붙고, 옛것이 누구 것인지 모르므로 남는다.
    REQUIRE(asset_test::WithBorrow<Material>(source, material, [&](Material& value) noexcept {
        return SetNode(env, value.graph, SkyNodeId, objectOf(BrickTwinIdValue));
    }));
    REQUIRE(sync(changed));
    CHECK(changed);
    const ObjectHandle appended[] = {brick, sky, twin};
    CHECK(texturesAre(appended));
    REQUIRE(sync(changed));
    CHECK(!changed);

    // 다시 등록하면 정확한 목록이다(재경유 노드는 판정에 들지 않는다).
    const ObjectHandle exact[] = {brick, twin};
    {
        auto registered = registerLayer();
        REQUIRE(registered);
        REQUIRE(sync(changed));
        CHECK(changed);
        CHECK(texturesAre(exact));

        // 등록할 노드를 함수 안으로 옮긴다.
        REQUIRE(asset_test::WithBorrow<MaterialFunction>(
            source, function, [&](MaterialFunction& value) noexcept {
                value.graph.domain = source.Names()->TryIntern("MaterialFunction").Value();
                return AddNode(env, value.graph, Guid{0x51, 1}, TextureLayerNodeType,
                               layerOf(SkyIdValue));
            }));
        REQUIRE(asset_test::WithBorrow<Material>(source, material, [&](Material& value) noexcept {
            material::FunctionCallProperties call(source.ObjectAllocator());
            call.materialFunction.assetId = asset_test::FixedId(UnknownFunctionIdValue);
            value.graph.graphs.Clear();
            return AddNode(env, value.graph, Guid{0x50, 4}, "Material.FunctionCall", call);
        }));
        REQUIRE(sync(changed));
        CHECK(changed);
        CHECK(texturesAre(Span<const ObjectHandle>(&sky, 1)));
    }

    REQUIRE(sync(changed));
    CHECK(!changed);
    CHECK(texturesAre(Span<const ObjectHandle>(&sky, 1)));
}

// 모으기 경계(opener 없음·함수 순환·잘못된 형)와 실제 소스 위 번역 키 무효화다.
TEST(MaterialCook_GatherEdgesAndSourceKey) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready());
    REQUIRE(RegisterMaterialTypes(env.modules));
    REQUIRE(RegisterCurveAtlasTypes(env.modules));
    ObjectRegistry& source = *env.source;
    const ObjectAccessContext access = source.OwnerAccess();
    TestOpener opener(env.allocator);

    RootRef<Package> packages[8];
    const ObjectHandle material =
        MakeAsset<Material>(env, EdgeMaterialIdValue, packages[0], opener);
    const ObjectHandle first =
        MakeAsset<MaterialFunction>(env, FirstFunctionIdValue, packages[1], opener);
    const ObjectHandle second =
        MakeAsset<MaterialFunction>(env, SecondFunctionIdValue, packages[2], opener);
    const ObjectHandle brick = MakeAsset<Texture2D>(env, BrickIdValue, packages[3], opener);
    const ObjectHandle twin = MakeAsset<Texture2D>(env, BrickTwinIdValue, packages[4], opener);
    const ObjectHandle sky = MakeAsset<TextureCube>(env, SkyIdValue, packages[5], opener);
    const ObjectHandle curve = MakeAsset<ColorCurveAsset>(env, CurveIdValue, packages[6], opener);
    const ObjectHandle collection =
        MakeAsset<ParameterCollection>(env, CollectionIdValue, packages[7], opener);
    REQUIRE(!material.IsNull() && !first.IsNull() && !second.IsNull() && !brick.IsNull() &&
            !twin.IsNull() && !sky.IsNull() && !curve.IsNull() && !collection.IsNull());

    REQUIRE(asset_test::WithBorrow<ColorCurveAsset>(
        source, curve,
        [&](ColorCurveAsset& value) noexcept { return value.r.TryAddKey(0.0f, 0.25f).IsOk(); }));
    // F1 → F2 → F1 순환이다. F1은 색 커브도 쓴다.
    REQUIRE(asset_test::WithBorrow<MaterialFunction>(
        source, first, [&](MaterialFunction& value) noexcept {
            material::FunctionCallProperties call(source.ObjectAllocator());
            call.materialFunction.assetId = asset_test::FixedId(SecondFunctionIdValue);
            material::ColorRampProperties ramp;
            ramp.colorCurve.assetId = asset_test::FixedId(CurveIdValue);
            value.graph.domain = source.Names()->TryIntern("MaterialFunction").Value();
            return AddNode(env, value.graph, Guid{0x41, 1}, "Material.FunctionCall", call) &&
                   AddNode(env, value.graph, Guid{0x41, 2}, "Material.ColorRamp", ramp);
        }));
    REQUIRE(asset_test::WithBorrow<MaterialFunction>(
        source, second, [&](MaterialFunction& value) noexcept {
            material::FunctionCallProperties call(source.ObjectAllocator());
            call.materialFunction.assetId = asset_test::FixedId(FirstFunctionIdValue);
            value.graph.domain = source.Names()->TryIntern("MaterialFunction").Value();
            return AddNode(env, value.graph, Guid{0x42, 1}, "Material.FunctionCall", call);
        }));
    // 머티리얼: F1 호출, 텍스처 파라미터(기본 벽돌), 자기 자신을 가리키는 텍스처 샘플, 컬렉션.
    REQUIRE(asset_test::WithBorrow<Material>(source, material, [&](Material& value) noexcept {
        material::FunctionCallProperties call(source.ObjectAllocator());
        call.materialFunction.assetId = asset_test::FixedId(FirstFunctionIdValue);
        material::TextureSampleProperties wrong(source.ObjectAllocator());
        wrong.texture.assetId = asset_test::FixedId(EdgeMaterialIdValue);
        material::ParameterCollectionValueProperties fog;
        fog.collection.assetId = asset_test::FixedId(CollectionIdValue);
        value.graph.domain = source.Names()->TryIntern("Material").Value();
        return AddNode(env, value.graph, Guid{0x40, 1}, "Material.FunctionCall", call) &&
               AddNode(env, value.graph, Guid{0x40, 2}, "Material.TextureSample", wrong) &&
               AddNode(env, value.graph, TextureParameterNodeId, "Material.TextureObjectParameter",
                       TextureParameter(env, BrickIdValue)) &&
               AddNode(env, value.graph, Guid{0x40, 4}, "Material.ParameterCollectionValue", fog);
    }));

    // opener가 없으면 InvalidArgument다.
    MaterialCookSources sources(env.allocator);
    auto nodes = material::MaterialNodeLibrary::Get().Current();
    REQUIRE(nodes);
    const MaterialCookGatherContext closed{&source, access, nullptr, nodes.Value().Get()};
    // 노드 스냅숏이 없어도 InvalidArgument다.
    const MaterialCookGatherContext blind{&source, access, &opener, nullptr};
    REQUIRE(asset_test::WithBorrow<Material>(source, material, [&](Material& value) noexcept {
        return sources.Gather(closed, value.graph).Error() == ErrorCode::InvalidArgument &&
               sources.Gather(blind, value.graph).Error() == ErrorCode::InvalidArgument;
    }));

    // 순환은 끝나고 두 함수가 모두 있다. 텍스처 역할의 머티리얼은 object null이고 사실이 없다.
    const MaterialCookGatherContext gather{&source, access, &opener, nodes.Value().Get()};
    REQUIRE(asset_test::WithBorrow<Material>(source, material, [&](Material& value) noexcept {
        return sources.Gather(gather, value.graph).IsOk();
    }));
    CHECK(sources.FindFunction(asset_test::FixedId(FirstFunctionIdValue).value) != nullptr);
    CHECK(sources.FindFunction(asset_test::FixedId(SecondFunctionIdValue).value) != nullptr);
    bool wrongSeen = false;
    for (const MaterialCookReference& reference : sources.References()) {
        if (reference.asset == asset_test::FixedId(EdgeMaterialIdValue)) {
            wrongSeen = true;
            CHECK(reference.role == material::MaterialAssetReferenceRole::Texture);
            CHECK(reference.object.IsNull());
        }
    }

    CHECK(wrongSeen);
    CHECK(sources.FindTexture(asset_test::FixedId(EdgeMaterialIdValue).value) == nullptr);

    // 실제 소스 위 키다(카탈로그는 Registry의 NamePool).
    MaterialCookCatalog catalog(env.allocator, *source.Names());
    REQUIRE(catalog.Initialize());
    const material::MaterialTraitsDesc traits{};
    auto keyNow = [&](ContentHash& out) noexcept {
        return asset_test::WithBorrow<Material>(source, material, [&](Material& value) noexcept {
            MaterialCookSources current(env.allocator);
            if (!current.Gather(gather, value.graph)) {
                return false;
            }

            MaterialTranslationKeyDesc desc;
            desc.catalog = &catalog;
            desc.registry = &source;
            desc.access = access;
            desc.root = &value.graph;
            desc.traits = &traits;
            desc.sources = &current;
            auto key = ComputeMaterialTranslationKey(desc);
            if (!key) {
                return false;
            }

            out = key.Value();
            return true;
        });
    };

    ContentHash base;
    REQUIRE(keyNow(base));
    ContentHash again;
    REQUIRE(keyNow(again));
    CHECK(again == base);

    // 커브 키 값을 바꾸면 다르다.
    REQUIRE(asset_test::WithBorrow<ColorCurveAsset>(
        source, curve,
        [&](ColorCurveAsset& value) noexcept { return value.r.TryAddKey(1.0f, 0.5f).IsOk(); }));
    ContentHash curveChanged;
    REQUIRE(keyNow(curveChanged));
    CHECK(!(curveChanged == base));

    // 텍스처 사실(주소 모드)을 바꾸면 다르다.
    REQUIRE(asset_test::WithBorrow<Texture2D>(source, brick, [&](Texture2D& value) noexcept {
        value.addressX = TextureAddress::Mirror;
        return true;
    }));
    ContentHash factsChanged;
    REQUIRE(keyNow(factsChanged));
    CHECK(!(factsChanged == curveChanged));

    // 컬렉션 layout(scalar 하나 더)을 바꾸면 다르다.
    REQUIRE(asset_test::WithBorrow<ParameterCollection>(
        source, collection, [&](ParameterCollection& value) noexcept {
            material::ScalarCollectionParameter scalar;
            scalar.id = Guid{0x75, 1};
            return value.scalars.TryPushBack(scalar).IsOk();
        }));
    ContentHash layoutChanged;
    REQUIRE(keyNow(layoutChanged));
    CHECK(!(layoutChanged == factsChanged));

    // 함수 그래프(F2에 노드 하나)를 바꾸면 다르다.
    REQUIRE(asset_test::WithBorrow<MaterialFunction>(
        source, second, [&](MaterialFunction& value) noexcept {
            material::TextureObjectProperties object;
            object.texture.assetId = asset_test::FixedId(SkyIdValue);
            return AddNode(env, value.graph, Guid{0x42, 2}, "Material.TextureObject", object);
        }));
    ContentHash functionChanged;
    REQUIRE(keyNow(functionChanged));
    CHECK(!(functionChanged == layoutChanged));

    // 텍스처 파라미터 기본값을 사실이 같은 쌍둥이로 바꾸면 같고, 큐브로 바꾸면 다르다.
    REQUIRE(asset_test::WithBorrow<Texture2D>(source, twin, [&](Texture2D& value) noexcept {
        value.addressX = TextureAddress::Mirror;
        return true;
    }));
    REQUIRE(asset_test::WithBorrow<Material>(source, material, [&](Material& value) noexcept {
        return SetNode(env, value.graph, TextureParameterNodeId,
                       TextureParameter(env, BrickTwinIdValue));
    }));
    ContentHash twinDefault;
    REQUIRE(keyNow(twinDefault));
    CHECK(twinDefault == functionChanged);
    REQUIRE(asset_test::WithBorrow<Material>(source, material, [&](Material& value) noexcept {
        return SetNode(env, value.graph, TextureParameterNodeId, TextureParameter(env, SkyIdValue));
    }));
    ContentHash cubeDefault;
    REQUIRE(keyNow(cubeDefault));
    CHECK(!(cubeDefault == twinDefault));

    // 파라미터가 아닌 텍스처 참조는 AssetId가 키에 든다(TextureSample은 노드 전체가 semantic hash에
    // 들어 원래부터 그렇다): 사실이 같은 쌍둥이로 바꿔도 키가 다르다.
    const auto sampleOf = [&](uint64 texture) noexcept {
        return asset_test::WithBorrow<Material>(source, material, [&](Material& value) noexcept {
            material::TextureSampleProperties sample(source.ObjectAllocator());
            sample.texture.assetId = asset_test::FixedId(texture);
            return SetNode(env, value.graph, Guid{0x40, 2}, sample);
        });
    };
    REQUIRE(sampleOf(BrickIdValue));
    ContentHash brickSample;
    REQUIRE(keyNow(brickSample));
    REQUIRE(sampleOf(BrickTwinIdValue));
    ContentHash twinSample;
    REQUIRE(keyNow(twinSample));
    CHECK(!(twinSample == brickSample));

    // 이름이 빈 파라미터 샘플은 보통 샘플이라(UE) 텍스처 필드가 비의미여도 AssetId가 키에 든다
    // (12.8절 MS3d1 — 모듈 텍스처 테이블이 AssetId로 slot을 합친다). 이름이 있으면 기본값이라
    // 사실만이다.
    const auto parameterSampleOf = [&](uint64 texture, StringView name) noexcept {
        return asset_test::WithBorrow<Material>(source, material, [&](Material& value) noexcept {
            material::TextureSampleParameter2DProperties sample(source.ObjectAllocator());
            sample.texture.assetId = asset_test::FixedId(texture);
            sample.parameterId = Guid{0x76, 1};
            if (!name.IsEmpty()) {
                sample.parameterName = source.Names()->TryIntern(name).Value();
            }

            const Guid node{0x40, 5};
            for (const nodegraph::GraphNode& existing : value.graph.graphs[0].nodes) {
                if (existing.id == node) {
                    return SetNode(env, value.graph, node, sample);
                }
            }

            return AddNode(env, value.graph, node, "Material.TextureSampleParameter2D", sample);
        });
    };
    REQUIRE(parameterSampleOf(BrickIdValue, ""));
    ContentHash unnamedBrick;
    REQUIRE(keyNow(unnamedBrick));
    REQUIRE(parameterSampleOf(BrickTwinIdValue, ""));
    ContentHash unnamedTwin;
    REQUIRE(keyNow(unnamedTwin));
    CHECK(!(unnamedTwin == unnamedBrick));
    REQUIRE(parameterSampleOf(BrickIdValue, "Albedo"));
    ContentHash namedBrick;
    REQUIRE(keyNow(namedBrick));
    REQUIRE(parameterSampleOf(BrickTwinIdValue, "Albedo"));
    ContentHash namedTwin;
    REQUIRE(keyNow(namedTwin));
    CHECK(namedTwin == namedBrick);
}

// 함수 인스턴스 override 테이블(12.9절 MS6c 1·5·6항): 부른 인스턴스 → 부모 순으로 (parameterId,
// callPath, 종류)마다 가장 가까운 것(한 인스턴스 안은 처음 것)이고, 텍스처 override 대상은 Texture
// 참조로 모인다. 키는 static 값·텍스처 사실, 빈 callPath 항목의 숫자 값·텍스처 AssetId가 바뀌면
// 바뀌고, callPath가 있는 숫자 값은 그대로다.
TEST(MaterialCook_GatherFunctionInstanceOverrides) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready());
    REQUIRE(RegisterMaterialTypes(env.modules));
    REQUIRE(RegisterCurveAtlasTypes(env.modules));
    ObjectRegistry& source = *env.source;
    const ObjectAccessContext access = source.OwnerAccess();
    TestOpener opener(env.allocator);
    constexpr uint64 BaseIdValue = 0x9c0;
    constexpr uint64 ParentIdValue = 0x9c1;
    constexpr uint64 LeafIdValue = 0x9c2;
    constexpr uint64 CallerIdValue = 0x9c3;
    const Guid scalarId{0x77, 1};
    const Guid switchId{0x77, 2};
    const Guid textureId{0x77, 3};
    const Guid nestedCall{0x77, 4};

    RootRef<Package> packages[7];
    const ObjectHandle base = MakeAsset<MaterialFunction>(env, BaseIdValue, packages[0], opener);
    const ObjectHandle parent =
        MakeAsset<MaterialFunctionInstance>(env, ParentIdValue, packages[1], opener);
    const ObjectHandle leaf =
        MakeAsset<MaterialFunctionInstance>(env, LeafIdValue, packages[2], opener);
    const ObjectHandle material = MakeAsset<Material>(env, CallerIdValue, packages[3], opener);
    const ObjectHandle brick = MakeAsset<Texture2D>(env, BrickIdValue, packages[4], opener);
    const ObjectHandle twin = MakeAsset<Texture2D>(env, BrickTwinIdValue, packages[5], opener);
    const ObjectHandle sky = MakeAsset<TextureCube>(env, SkyIdValue, packages[6], opener);
    REQUIRE(!base.IsNull() && !parent.IsNull() && !leaf.IsNull() && !material.IsNull() &&
            !brick.IsNull() && !twin.IsNull() && !sky.IsNull());

    REQUIRE(asset_test::WithBorrow<MaterialFunction>(
        source, base, [&](MaterialFunction& value) noexcept {
            material::ScalarParameterProperties scalar;
            scalar.parameterName = source.Names()->TryIntern("Gloss").Value();
            scalar.parameterId = scalarId;
            value.graph.domain = source.Names()->TryIntern("MaterialFunction").Value();
            return AddNode(env, value.graph, Guid{0x43, 1}, "Material.ScalarParameter", scalar);
        }));
    const auto setTexture = [&](ObjectHandle owner, MaterialFunctionInstance& value,
                                ObjectHandle texture) noexcept {
        if (!source.ClearElements(access, owner, value.textureOverrides)) {
            return false;
        }

        auto index = source.AddElement(access, owner, value.textureOverrides);
        if (!index) {
            return false;
        }

        value.textureOverrides[index.Value()].key.parameterId = textureId;
        return source
            .SetElementReference(access, owner, value.textureOverrides, index.Value(),
                                 value.textureOverrides[index.Value()].value, texture)
            .IsOk();
    };
    // 부모: Scalar 0.5(중첩 호출 callPath), StaticSwitch 참, 텍스처 벽돌, 글꼴을 고르지 않은 글꼴
    // 칸(override가 아니다).
    REQUIRE(asset_test::WithBorrow<MaterialFunctionInstance>(
        source, parent, [&](MaterialFunctionInstance& value) noexcept {
            material::ScalarParameterOverride scalar(value.scalarOverrides.GetAllocator());
            scalar.key.parameterId = scalarId;
            scalar.value = 0.5f;
            material::ScalarParameterOverride nested(value.scalarOverrides.GetAllocator());
            nested.key.parameterId = scalarId;
            nested.value = 0.25f;
            material::StaticSwitchOverride flag(value.staticSwitchOverrides.GetAllocator());
            flag.key.parameterId = switchId;
            flag.value = true;
            return source.SetReference(access, parent, value.parent, base).IsOk() &&
                   value.scalarOverrides.TryPushBack(Move(scalar)).IsOk() &&
                   nested.key.scope.callPath.TryPushBack(nestedCall).IsOk() &&
                   value.scalarOverrides.TryPushBack(Move(nested)).IsOk() &&
                   value.staticSwitchOverrides.TryPushBack(Move(flag)).IsOk() &&
                   source.AddElement(access, parent, value.fontOverrides).IsOk() &&
                   setTexture(parent, value, brick);
        }));
    // 잎: Scalar 0.75 두 번(처음 것), StaticSwitch 거짓.
    const auto setLeaf = [&](float scalarValue, bool flagValue) noexcept {
        return asset_test::WithBorrow<MaterialFunctionInstance>(
            source, leaf, [&](MaterialFunctionInstance& value) noexcept {
                value.scalarOverrides.Clear();
                value.staticSwitchOverrides.Clear();
                material::ScalarParameterOverride first(value.scalarOverrides.GetAllocator());
                first.key.parameterId = scalarId;
                first.value = scalarValue;
                material::ScalarParameterOverride later(value.scalarOverrides.GetAllocator());
                later.key.parameterId = scalarId;
                later.value = 9.0f;
                material::StaticSwitchOverride flag(value.staticSwitchOverrides.GetAllocator());
                flag.key.parameterId = switchId;
                flag.value = flagValue;
                return source.SetReference(access, leaf, value.parent, parent).IsOk() &&
                       value.scalarOverrides.TryPushBack(Move(first)).IsOk() &&
                       value.scalarOverrides.TryPushBack(Move(later)).IsOk() &&
                       value.staticSwitchOverrides.TryPushBack(Move(flag)).IsOk();
            });
    };
    REQUIRE(setLeaf(0.75f, false));
    REQUIRE(asset_test::WithBorrow<Material>(source, material, [&](Material& value) noexcept {
        material::FunctionCallProperties call(source.ObjectAllocator());
        call.materialFunction.assetId = asset_test::FixedId(LeafIdValue);
        value.graph.domain = source.Names()->TryIntern("Material").Value();
        return AddNode(env, value.graph, Guid{0x44, 1}, "Material.FunctionCall", call);
    }));

    auto nodes = material::MaterialNodeLibrary::Get().Current();
    REQUIRE(nodes);
    const MaterialCookGatherContext gather{&source, access, &opener, nodes.Value().Get()};
    MaterialCookSources sources(env.allocator);
    REQUIRE(asset_test::WithBorrow<Material>(source, material, [&](Material& value) noexcept {
        return sources.Gather(gather, value.graph).IsOk();
    }));
    const material::MaterialGraphSnapshot* snapshot =
        sources.FindFunction(asset_test::FixedId(LeafIdValue).value);
    REQUIRE(snapshot != nullptr);
    using material::MaterialParameterType;
    const Span<const Guid> none;
    const Guid nestedPath[] = {nestedCall};
    const auto* scalar = material::FindMaterialFunctionParameterOverride(
        snapshot->overrides, scalarId, none, MaterialParameterType::Scalar);
    REQUIRE(scalar != nullptr);
    CHECK(scalar->values[0] == 0.75);
    const auto* nested = material::FindMaterialFunctionParameterOverride(
        snapshot->overrides, scalarId, Span<const Guid>(nestedPath), MaterialParameterType::Scalar);
    REQUIRE(nested != nullptr);
    CHECK(nested->values[0] == 0.25);
    const auto* flag = material::FindMaterialFunctionParameterOverride(
        snapshot->overrides, switchId, none, MaterialParameterType::StaticSwitch);
    REQUIRE(flag != nullptr);
    CHECK(flag->values[0] == 0.0);
    const auto* texture = material::FindMaterialFunctionParameterOverride(
        snapshot->overrides, textureId, none, MaterialParameterType::Texture);
    REQUIRE(texture != nullptr);
    CHECK(texture->texture == asset_test::FixedId(BrickIdValue).value);
    CHECK(snapshot->overrides.Size() == 4);
    // 정렬: parameterId 순, 같으면 짧은 callPath 먼저.
    for (usize index = 1; index < snapshot->overrides.Size(); ++index) {
        CHECK(!GuidLess(snapshot->overrides[index].parameterId,
                        snapshot->overrides[index - 1].parameterId));
    }

    CHECK(sources.FindTexture(asset_test::FixedId(BrickIdValue).value) != nullptr);
    bool textureReference = false;
    for (const MaterialCookReference& reference : sources.References()) {
        textureReference =
            textureReference || (reference.asset == asset_test::FixedId(BrickIdValue) &&
                                 reference.role == material::MaterialAssetReferenceRole::Texture);
    }

    CHECK(textureReference);

    MaterialCookCatalog catalog(env.allocator, *source.Names());
    REQUIRE(catalog.Initialize());
    const material::MaterialTraitsDesc traits{};
    const auto keyNow = [&](ContentHash& out) noexcept {
        return asset_test::WithBorrow<Material>(source, material, [&](Material& value) noexcept {
            MaterialCookSources current(env.allocator);
            if (!current.Gather(gather, value.graph)) {
                return false;
            }

            MaterialTranslationKeyDesc desc;
            desc.catalog = &catalog;
            desc.registry = &source;
            desc.access = access;
            desc.root = &value.graph;
            desc.traits = &traits;
            desc.sources = &current;
            auto key = ComputeMaterialTranslationKey(desc);
            if (!key) {
                return false;
            }

            out = key.Value();
            return true;
        });
    };

    ContentHash baseKey;
    REQUIRE(keyNow(baseKey));
    // callPath가 있는 숫자 값은 키 밖이다(처리기가 다시 읽는다).
    REQUIRE(asset_test::WithBorrow<MaterialFunctionInstance>(
        source, parent, [&](MaterialFunctionInstance& value) noexcept {
            value.scalarOverrides[1].value = 0.375f;
            return true;
        }));
    ContentHash nestedChanged;
    REQUIRE(keyNow(nestedChanged));
    CHECK(nestedChanged == baseKey);
    // 빈 callPath 숫자 값은 키에 든다(공유 파라미터 충돌이 적중으로 숨지 않게).
    REQUIRE(setLeaf(0.125f, false));
    ContentHash scalarChanged;
    REQUIRE(keyNow(scalarChanged));
    CHECK(!(scalarChanged == baseKey));
    // static 값은 키에 든다.
    REQUIRE(setLeaf(0.125f, true));
    ContentHash switchChanged;
    REQUIRE(keyNow(switchChanged));
    CHECK(!(switchChanged == baseKey));
    // 빈 callPath 텍스처는 AssetId도 키에 든다: 사실이 같은 쌍둥이도 다르고, 큐브도 다르다.
    REQUIRE(asset_test::WithBorrow<MaterialFunctionInstance>(
        source, parent,
        [&](MaterialFunctionInstance& value) noexcept { return setTexture(parent, value, twin); }));
    ContentHash twinTexture;
    REQUIRE(keyNow(twinTexture));
    CHECK(!(twinTexture == switchChanged));
    REQUIRE(asset_test::WithBorrow<MaterialFunctionInstance>(
        source, parent,
        [&](MaterialFunctionInstance& value) noexcept { return setTexture(parent, value, sky); }));
    ContentHash cubeTexture;
    REQUIRE(keyNow(cubeTexture));
    CHECK(!(cubeTexture == twinTexture));
}

// 사용자 aggregate 모으기(6.12절 개정 88): Aggregate 노드가 가리키는 aggregate와 그 중첩
// aggregate를 Aggregate 역할로 열어 칸 목록(이름·종류·중첩 AssetId·기본값)을 모으고, 중첩 순환은
// 끝난다. 다른 형을 가리키면 object null이고 snapshot이 없다. 키는 칸 기본값·이름이 바뀌면 바뀐다.
TEST(MaterialCook_GatherAggregates) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready());
    REQUIRE(RegisterMaterialTypes(env.modules));
    ObjectRegistry& source = *env.source;
    const ObjectAccessContext access = source.OwnerAccess();
    TestOpener opener(env.allocator);

    RootRef<Package> packages[4];
    const ObjectHandle material =
        MakeAsset<Material>(env, AggregateMaterialIdValue, packages[0], opener);
    const ObjectHandle outer =
        MakeAsset<MaterialAggregate>(env, OuterAggregateIdValue, packages[1], opener);
    const ObjectHandle inner =
        MakeAsset<MaterialAggregate>(env, InnerAggregateIdValue, packages[2], opener);
    const ObjectHandle brick = MakeAsset<Texture2D>(env, BrickIdValue, packages[3], opener);
    REQUIRE(!material.IsNull() && !outer.IsNull() && !inner.IsNull() && !brick.IsNull());

    // 칸 하나를 더한다(nested가 null이 아니면 Aggregate 종류의 중첩 참조).
    const auto addAttribute = [&](ObjectHandle owner, StringView name,
                                  material::MaterialAggregateAttributeType type,
                                  ObjectHandle nested, float x) noexcept {
        return asset_test::WithBorrow<MaterialAggregate>(
            source, owner, [&](MaterialAggregate& value) noexcept {
                auto index = source.AddElement(access, owner, value.attributes);
                auto interned = source.Names()->TryIntern(name);
                if (!index || !interned) {
                    return false;
                }

                MaterialAggregateAttribute& attribute = value.attributes[index.Value()];
                attribute.name = interned.Value();
                attribute.type = type;
                attribute.defaultValue = Vec4(x, 0.0f, 0.0f, 0.0f);
                return nested.IsNull() ||
                       source
                           .SetElementReference(access, owner, value.attributes, index.Value(),
                                                attribute.aggregate, nested)
                           .IsOk();
            });
    };
    REQUIRE(addAttribute(outer, "Inner", material::MaterialAggregateAttributeType::Aggregate, inner,
                         0.0f));
    REQUIRE(addAttribute(outer, "Scale", material::MaterialAggregateAttributeType::Float1,
                         ObjectHandle{}, 2.0f));
    REQUIRE(addAttribute(inner, "Value", material::MaterialAggregateAttributeType::Float1,
                         ObjectHandle{}, 0.7f));
    REQUIRE(addAttribute(inner, "Back", material::MaterialAggregateAttributeType::Aggregate, outer,
                         0.0f));

    // 머티리얼: 바깥 aggregate 노드와 텍스처를 가리키는 aggregate 노드다.
    REQUIRE(asset_test::WithBorrow<Material>(source, material, [&](Material& value) noexcept {
        material::AggregateProperties user(source.ObjectAllocator());
        user.kind = material::AggregateKind::UserDefined;
        user.userAggregate.assetId = asset_test::FixedId(OuterAggregateIdValue);
        material::AggregateProperties wrong(source.ObjectAllocator());
        wrong.kind = material::AggregateKind::UserDefined;
        wrong.userAggregate.assetId = asset_test::FixedId(BrickIdValue);
        value.graph.domain = source.Names()->TryIntern("Material").Value();
        return AddNode(env, value.graph, Guid{0x50, 1}, "Material.Aggregate", user) &&
               AddNode(env, value.graph, Guid{0x50, 2}, "Material.Aggregate", wrong);
    }));

    auto nodes = material::MaterialNodeLibrary::Get().Current();
    REQUIRE(nodes);
    const MaterialCookGatherContext gather{&source, access, &opener, nodes.Value().Get()};
    MaterialCookSources sources(env.allocator);
    REQUIRE(asset_test::WithBorrow<Material>(source, material, [&](Material& value) noexcept {
        return sources.Gather(gather, value.graph).IsOk();
    }));

    const material::MaterialAggregateSnapshot* outerSnapshot =
        sources.FindAggregate(asset_test::FixedId(OuterAggregateIdValue).value);
    REQUIRE(outerSnapshot != nullptr);
    REQUIRE(outerSnapshot->attributes.Size() == 2);
    CHECK(outerSnapshot->attributes[0].name == "Inner");
    CHECK(outerSnapshot->attributes[0].type == material::MaterialAggregateAttributeType::Aggregate);
    CHECK(outerSnapshot->attributes[0].aggregate ==
          asset_test::FixedId(InnerAggregateIdValue).value);
    CHECK(outerSnapshot->attributes[1].name == "Scale");
    CHECK(outerSnapshot->attributes[1].aggregate == Guid{});
    CHECK(outerSnapshot->attributes[1].defaultValue[0] == 2.0f);
    const material::MaterialAggregateSnapshot* innerSnapshot =
        sources.FindAggregate(asset_test::FixedId(InnerAggregateIdValue).value);
    REQUIRE(innerSnapshot != nullptr);
    REQUIRE(innerSnapshot->attributes.Size() == 2);
    CHECK(innerSnapshot->attributes[0].name == "Value");
    CHECK(innerSnapshot->attributes[1].aggregate ==
          asset_test::FixedId(OuterAggregateIdValue).value);
    CHECK(sources.FindAggregate(asset_test::FixedId(BrickIdValue).value) == nullptr);

    usize aggregates = 0;
    bool wrongSeen = false;
    for (const MaterialCookReference& reference : sources.References()) {
        if (reference.role != material::MaterialAssetReferenceRole::Aggregate) {
            continue;
        }

        if (reference.asset == asset_test::FixedId(BrickIdValue)) {
            wrongSeen = true;
            CHECK(reference.object.IsNull());
        } else {
            ++aggregates;
            CHECK(!reference.object.IsNull());
        }
    }

    CHECK(aggregates == 2);
    CHECK(wrongSeen);

    // aggregate는 Build 의존이라 Hard 필드가 바뀌지 않는다.
    bool changed = true;
    REQUIRE(SyncMaterialReferences(gather, material, changed));
    CHECK(!changed);

    MaterialCookCatalog catalog(env.allocator, *source.Names());
    REQUIRE(catalog.Initialize());
    const material::MaterialTraitsDesc traits{};
    auto keyNow = [&](ContentHash& out) noexcept {
        return asset_test::WithBorrow<Material>(source, material, [&](Material& value) noexcept {
            MaterialCookSources current(env.allocator);
            if (!current.Gather(gather, value.graph)) {
                return false;
            }

            MaterialTranslationKeyDesc desc;
            desc.catalog = &catalog;
            desc.registry = &source;
            desc.access = access;
            desc.root = &value.graph;
            desc.traits = &traits;
            desc.sources = &current;
            auto key = ComputeMaterialTranslationKey(desc);
            if (!key) {
                return false;
            }

            out = key.Value();
            return true;
        });
    };

    ContentHash base;
    REQUIRE(keyNow(base));
    ContentHash again;
    REQUIRE(keyNow(again));
    CHECK(again == base);

    // 중첩 aggregate의 칸 기본값을 바꾸면 다르다.
    REQUIRE(asset_test::WithBorrow<MaterialAggregate>(source, inner,
                                                      [&](MaterialAggregate& value) noexcept {
                                                          value.attributes[0].defaultValue.x = 0.9f;
                                                          return true;
                                                      }));
    ContentHash defaultChanged;
    REQUIRE(keyNow(defaultChanged));
    CHECK(!(defaultChanged == base));

    // 칸 이름을 바꾸면 다르다.
    REQUIRE(asset_test::WithBorrow<MaterialAggregate>(
        source, outer, [&](MaterialAggregate& value) noexcept {
            value.attributes[1].name = source.Names()->TryIntern("Gain").Value();
            return true;
        }));
    ContentHash nameChanged;
    REQUIRE(keyNow(nameChanged));
    CHECK(!(nameChanged == defaultChanged));
}
#endif

// MS12a2(6.14절 1·3항): 그래프 SVT 노드와 함수 인스턴스 SVT override 대상은 SparseVolumeTexture
// 역할 참조로 모이고(클래스가 SVT가 아니면 object null — 테이블에 들지 않는다), 함수 override
// 테이블에 SVT 항목(값 null인 override는 건너뜀)이 생긴다. 동기화는
// Material::referencedSparseVolumeTextures를 AssetId 순으로 채우고, 테이블에서 빠지면 대조가 그
// AssetId를 찾는다.
TEST(MaterialCook_GatherSparseVolumeTextureReferences) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready());
    REQUIRE(RegisterMaterialTypes(env.modules));
    ObjectRegistry& source = *env.source;
    const ObjectAccessContext access = source.OwnerAccess();
    TestOpener opener(env.allocator);
    constexpr uint64 BaseIdValue = 0xa10;
    constexpr uint64 InstanceIdValue = 0xa11;
    constexpr uint64 CallerIdValue = 0xa12;
    constexpr uint64 NodeVolumeIdValue = 0xa13;
    constexpr uint64 OverrideVolumeIdValue = 0xa14;
    const Guid volumeId{0x78, 1};
    const Guid emptyId{0x78, 2};

    RootRef<Package> packages[6];
    const ObjectHandle base = MakeAsset<MaterialFunction>(env, BaseIdValue, packages[0], opener);
    const ObjectHandle instance =
        MakeAsset<MaterialFunctionInstance>(env, InstanceIdValue, packages[1], opener);
    const ObjectHandle material = MakeAsset<Material>(env, CallerIdValue, packages[2], opener);
    const ObjectHandle nodeVolume =
        MakeAsset<StaticSparseVolumeTexture>(env, NodeVolumeIdValue, packages[3], opener);
    const ObjectHandle overrideVolume =
        MakeAsset<AnimatedSparseVolumeTexture>(env, OverrideVolumeIdValue, packages[4], opener);
    const ObjectHandle brick = MakeAsset<Texture2D>(env, BrickIdValue, packages[5], opener);
    REQUIRE(!base.IsNull() && !instance.IsNull() && !material.IsNull() && !nodeVolume.IsNull() &&
            !overrideVolume.IsNull() && !brick.IsNull());

    REQUIRE(asset_test::WithBorrow<MaterialFunction>(
        source, base, [&](MaterialFunction& value) noexcept {
            value.graph.domain = source.Names()->TryIntern("MaterialFunction").Value();
            return true;
        }));
    // 함수 인스턴스: SVT override 하나와 값 없는 SVT override 하나(건너뛴다).
    REQUIRE(asset_test::WithBorrow<MaterialFunctionInstance>(
        source, instance, [&](MaterialFunctionInstance& value) noexcept {
            auto& overrides = value.sparseVolumeTextureOverrides;
            auto first = source.AddElement(access, instance, overrides);
            if (!first) {
                return false;
            }

            overrides[first.Value()].key.parameterId = volumeId;
            if (!source.SetElementReference(access, instance, overrides, first.Value(),
                                            overrides[first.Value()].value, overrideVolume)) {
                return false;
            }

            auto empty = source.AddElement(access, instance, overrides);
            if (!empty) {
                return false;
            }

            overrides[empty.Value()].key.parameterId = emptyId;
            return source.SetReference(access, instance, value.parent, base).IsOk();
        }));
    // 머티리얼: 함수 인스턴스 호출, SVT 노드, 텍스처 에셋을 가리키는 SVT 노드(클래스 불일치).
    REQUIRE(asset_test::WithBorrow<Material>(source, material, [&](Material& value) noexcept {
        material::FunctionCallProperties call(source.ObjectAllocator());
        call.materialFunction.assetId = asset_test::FixedId(InstanceIdValue);
        material::SparseVolumeTextureObjectProperties volume;
        volume.sparseVolumeTexture.assetId = asset_test::FixedId(NodeVolumeIdValue);
        material::SparseVolumeTextureObjectProperties wrong;
        wrong.sparseVolumeTexture.assetId = asset_test::FixedId(BrickIdValue);
        value.graph.domain = source.Names()->TryIntern("Material").Value();
        return AddNode(env, value.graph, Guid{0x45, 1}, "Material.FunctionCall", call) &&
               AddNode(env, value.graph, Guid{0x45, 2}, "Material.SparseVolumeTextureObject",
                       volume) &&
               AddNode(env, value.graph, Guid{0x45, 3}, "Material.SparseVolumeTextureObject",
                       wrong);
    }));

    auto nodes = material::MaterialNodeLibrary::Get().Current();
    REQUIRE(nodes);
    const MaterialCookGatherContext gather{&source, access, &opener, nodes.Value().Get()};
    MaterialCookSources sources(env.allocator);
    REQUIRE(asset_test::WithBorrow<Material>(source, material, [&](Material& value) noexcept {
        return sources.Gather(gather, value.graph).IsOk();
    }));
    const material::MaterialGraphSnapshot* snapshot =
        sources.FindFunction(asset_test::FixedId(InstanceIdValue).value);
    REQUIRE(snapshot != nullptr);
    const Span<const Guid> none;
    const auto* volumeOverride = material::FindMaterialFunctionParameterOverride(
        snapshot->overrides, volumeId, none, material::MaterialParameterType::SparseVolumeTexture);
    REQUIRE(volumeOverride != nullptr);
    CHECK(volumeOverride->texture == asset_test::FixedId(OverrideVolumeIdValue).value);
    CHECK(material::FindMaterialFunctionParameterOverride(
              snapshot->overrides, emptyId, none,
              material::MaterialParameterType::SparseVolumeTexture) == nullptr);
    CHECK(snapshot->overrides.Size() == 1);

    // SVT 역할 참조: 두 SVT는 열리고, 텍스처 에셋은 object null이다.
    usize opened = 0;
    bool wrongClosed = false;
    for (const MaterialCookReference& reference : sources.References()) {
        if (reference.role != material::MaterialAssetReferenceRole::SparseVolumeTexture) {
            continue;
        }

        if (reference.asset == asset_test::FixedId(BrickIdValue)) {
            wrongClosed = reference.object.IsNull();
        } else {
            opened += reference.object.IsNull() ? 0 : 1;
        }
    }

    CHECK(opened == 2);
    CHECK(wrongClosed);

    // 사실(MS12b — 6.14절 6항): SVT 둘만 AssetId 순이고 주소 모드는 에셋 값이다.
    REQUIRE(sources.SparseVolumeTextures().Size() == 2);
    CHECK(sources.SparseVolumeTextures()[0].asset == asset_test::FixedId(NodeVolumeIdValue).value);
    CHECK(sources.SparseVolumeTextures()[1].asset ==
          asset_test::FixedId(OverrideVolumeIdValue).value);
    CHECK(sources.FindSparseVolumeTexture(asset_test::FixedId(BrickIdValue).value) == nullptr);

    // 번역 키는 주소 모드를 담는다. 되돌리면 같은 키다.
    MaterialCookCatalog catalog(env.allocator, *source.Names());
    REQUIRE(catalog.Initialize());
    const auto keyOf = [&]() noexcept {
        auto result = Result<ContentHash>::Failure(ErrorCode::InvalidArgument);
        (void)asset_test::WithBorrow<Material>(source, material, [&](Material& value) noexcept {
            if (!sources.Gather(gather, value.graph)) {
                return false;
            }

            const material::MaterialTraitsDesc traits;
            MaterialTranslationKeyDesc desc;
            desc.catalog = &catalog;
            desc.registry = &source;
            desc.access = access;
            desc.root = &value.graph;
            desc.traits = &traits;
            desc.sources = &sources;
            result = ComputeMaterialTranslationKey(desc);
            return true;
        });
        return result;
    };
    const auto setAddress = [&](TextureAddress address) noexcept {
        return asset_test::WithBorrow<StaticSparseVolumeTexture>(
            source, nodeVolume, [&](StaticSparseVolumeTexture& value) noexcept {
                value.addressY = address;
                return true;
            });
    };
    REQUIRE(setAddress(TextureAddress::Wrap));
    auto wrapKey = keyOf();
    REQUIRE(setAddress(TextureAddress::Mirror));
    auto mirrorKey = keyOf();
    REQUIRE(wrapKey);
    REQUIRE(mirrorKey);
    CHECK(sources.SparseVolumeTextures()[0].address[1] == TextureAddress::Mirror);
    CHECK(!(wrapKey.Value() == mirrorKey.Value()));
    REQUIRE(setAddress(TextureAddress::Wrap));
    auto restored = keyOf();
    REQUIRE(restored);
    CHECK(restored.Value() == wrapKey.Value());

    // 동기화: SVT 테이블은 AssetId 순 둘, 텍스처 테이블에는 들지 않는다. 두 번째는 바뀌지 않는다.
    bool changed = false;
    REQUIRE(SyncMaterialReferences(gather, material, changed));
    CHECK(changed);
    REQUIRE(SyncMaterialReferences(gather, material, changed));
    CHECK(!changed);
    REQUIRE(asset_test::WithBorrow<Material>(source, material, [&](Material& value) noexcept {
        return value.referencedSparseVolumeTextures.Size() == 2 &&
               value.referencedSparseVolumeTextures[0] == nodeVolume &&
               value.referencedSparseVolumeTextures[1] == overrideVolume &&
               value.referencedTextures.IsEmpty();
    }));

    // 저장된 테이블을 지워도 같은 테이블을 다시 만든다.
    REQUIRE(asset_test::WithBorrow<Material>(source, material, [&](Material& value) noexcept {
        return source.ClearReferences(access, material, value.referencedSparseVolumeTextures)
            .IsOk();
    }));
    MaterialCookReferenceTables tables(env.allocator);
    REQUIRE(CollectMaterialReferenceTables(gather, material, &sources, tables));
    REQUIRE(tables.all.sparseVolumeTextures.Size() == 2);
    CHECK(tables.all.sparseVolumeTextures[0] == nodeVolume);
    CHECK(tables.all.sparseVolumeTextures[1] == overrideVolume);
    CHECK(tables.all.textures.IsEmpty());
}

// 번역 키의 SVT 위치(6.14절 6항, 12.8절 MS3d1 규칙): 이름 있는 파라미터의 기본 SVT를 사실이 같은
// 다른 SVT로 바꾸면 키가 같고 사실이 다르면 다르다. 이름 없는 파라미터 표본과 SVT 노드의 참조는
// AssetId가 키에 든다.
TEST(MaterialCook_SparseVolumeTextureKeySites) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready());
    REQUIRE(RegisterMaterialTypes(env.modules));
    ObjectRegistry& source = *env.source;
    const ObjectAccessContext access = source.OwnerAccess();
    TestOpener opener(env.allocator);
    constexpr uint64 MaterialIdValue = 0xa40;
    constexpr uint64 VolumeIdValue = 0xa41;
    constexpr uint64 TwinIdValue = 0xa42;
    constexpr uint64 MirrorIdValue = 0xa43;
    constexpr Guid SampleNode{0x46, 1};
    RootRef<Package> packages[4];
    const ObjectHandle material = MakeAsset<Material>(env, MaterialIdValue, packages[0], opener);
    const ObjectHandle volume =
        MakeAsset<StaticSparseVolumeTexture>(env, VolumeIdValue, packages[1], opener);
    const ObjectHandle twin =
        MakeAsset<StaticSparseVolumeTexture>(env, TwinIdValue, packages[2], opener);
    const ObjectHandle mirror =
        MakeAsset<StaticSparseVolumeTexture>(env, MirrorIdValue, packages[3], opener);
    REQUIRE(!material.IsNull() && !volume.IsNull() && !twin.IsNull() && !mirror.IsNull());
    REQUIRE(asset_test::WithBorrow<StaticSparseVolumeTexture>(
        source, mirror, [](StaticSparseVolumeTexture& value) noexcept {
            value.addressZ = TextureAddress::Mirror;
            return true;
        }));

    auto nodes = material::MaterialNodeLibrary::Get().Current();
    REQUIRE(nodes);
    const MaterialCookGatherContext gather{&source, access, &opener, nodes.Value().Get()};
    MaterialCookCatalog catalog(env.allocator, *source.Names());
    REQUIRE(catalog.Initialize());
    // 노드 하나인 그래프의 키다(그래프를 새로 만든다).
    const auto keyWith = [&](StringView type, const auto& properties) noexcept {
        auto result = Result<ContentHash>::Failure(ErrorCode::InvalidArgument);
        (void)asset_test::WithBorrow<Material>(source, material, [&](Material& value) noexcept {
            value.graph.graphs.Clear();
            value.graph.domain = source.Names()->TryIntern("Material").Value();
            MaterialCookSources sources(env.allocator);
            if (!AddNode(env, value.graph, SampleNode, type, properties) ||
                !sources.Gather(gather, value.graph)) {
                return false;
            }

            const material::MaterialTraitsDesc traits;
            MaterialTranslationKeyDesc desc;
            desc.catalog = &catalog;
            desc.registry = &source;
            desc.access = access;
            desc.root = &value.graph;
            desc.traits = &traits;
            desc.sources = &sources;
            result = ComputeMaterialTranslationKey(desc);
            return true;
        });
        return result;
    };
    const auto parameterKey = [&](uint64 asset, StringView name) noexcept {
        material::SparseVolumeTextureSampleParameterProperties properties;
        properties.sparseVolumeTexture.assetId = asset_test::FixedId(asset);
        properties.parameterId = Guid{0x79, 1};
        if (!name.IsEmpty()) {
            properties.parameterName = source.Names()->TryIntern(name).Value();
        }

        return keyWith("Material.SparseVolumeTextureSampleParameter", properties);
    };
    const auto objectKey = [&](uint64 asset) noexcept {
        material::SparseVolumeTextureObjectProperties properties;
        properties.sparseVolumeTexture.assetId = asset_test::FixedId(asset);
        return keyWith("Material.SparseVolumeTextureObject", properties);
    };

    auto named = parameterKey(VolumeIdValue, "Smoke");
    auto namedTwin = parameterKey(TwinIdValue, "Smoke");
    auto namedMirror = parameterKey(MirrorIdValue, "Smoke");
    REQUIRE(named);
    REQUIRE(namedTwin);
    REQUIRE(namedMirror);
    CHECK(named.Value() == namedTwin.Value());
    CHECK(!(named.Value() == namedMirror.Value()));

    auto unnamed = parameterKey(VolumeIdValue, "");
    auto unnamedTwin = parameterKey(TwinIdValue, "");
    REQUIRE(unnamed);
    REQUIRE(unnamedTwin);
    CHECK(!(unnamed.Value() == unnamedTwin.Value()));

    auto object = objectKey(VolumeIdValue);
    auto objectTwin = objectKey(TwinIdValue);
    REQUIRE(object);
    REQUIRE(objectTwin);
    CHECK(!(object.Value() == objectTwin.Value()));
}

// VT5a(VirtualTexture 7.5절): 가상 텍스처 노드와 함수 인스턴스 override 대상은 VirtualTexture 역할
// 참조로 모이고(다른 클래스면 object null이고 테이블에 들지 않는다), 사실은 에셋의 내용 종류다.
// 번역 키가 내용 종류를 담는다. 동기화는 Material::referencedVirtualTextures를 AssetId 순으로
// 채운다.
TEST(MaterialCook_GatherVirtualTextureReferences) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready());
    REQUIRE(RegisterMaterialTypes(env.modules));
    ObjectRegistry& source = *env.source;
    const ObjectAccessContext access = source.OwnerAccess();
    TestOpener opener(env.allocator);
    constexpr uint64 BaseIdValue = 0xa50;
    constexpr uint64 InstanceIdValue = 0xa51;
    constexpr uint64 CallerIdValue = 0xa52;
    constexpr uint64 NodeGroundIdValue = 0xa53;
    constexpr uint64 OverrideGroundIdValue = 0xa54;
    const Guid groundId{0x7a, 1};
    const Guid emptyId{0x7a, 2};

    RootRef<Package> packages[6];
    const ObjectHandle base = MakeAsset<MaterialFunction>(env, BaseIdValue, packages[0], opener);
    const ObjectHandle instance =
        MakeAsset<MaterialFunctionInstance>(env, InstanceIdValue, packages[1], opener);
    const ObjectHandle material = MakeAsset<Material>(env, CallerIdValue, packages[2], opener);
    const ObjectHandle nodeGround =
        MakeAsset<RuntimeVirtualTexture>(env, NodeGroundIdValue, packages[3], opener);
    const ObjectHandle overrideGround =
        MakeAsset<RuntimeVirtualTexture>(env, OverrideGroundIdValue, packages[4], opener);
    const ObjectHandle brick = MakeAsset<Texture2D>(env, BrickIdValue, packages[5], opener);
    REQUIRE(!base.IsNull() && !instance.IsNull() && !material.IsNull() && !nodeGround.IsNull() &&
            !overrideGround.IsNull() && !brick.IsNull());
    const auto setContent = [&](VirtualTextureContent content) noexcept {
        return asset_test::WithBorrow<RuntimeVirtualTexture>(
            source, nodeGround, [&](RuntimeVirtualTexture& value) noexcept {
                value.content = content;
                return true;
            });
    };
    REQUIRE(setContent(VirtualTextureContent::WorldHeight));
    REQUIRE(asset_test::WithBorrow<MaterialFunction>(
        source, base, [&](MaterialFunction& value) noexcept {
            value.graph.domain = source.Names()->TryIntern("MaterialFunction").Value();
            return true;
        }));
    // 함수 인스턴스: override 하나와 값 없는 override 하나(건너뛴다).
    REQUIRE(asset_test::WithBorrow<MaterialFunctionInstance>(
        source, instance, [&](MaterialFunctionInstance& value) noexcept {
            auto& overrides = value.virtualTextureOverrides;
            auto first = source.AddElement(access, instance, overrides);
            if (!first) {
                return false;
            }

            overrides[first.Value()].key.parameterId = groundId;
            if (!source.SetElementReference(access, instance, overrides, first.Value(),
                                            overrides[first.Value()].value, overrideGround)) {
                return false;
            }

            auto empty = source.AddElement(access, instance, overrides);
            if (!empty) {
                return false;
            }

            overrides[empty.Value()].key.parameterId = emptyId;
            return source.SetReference(access, instance, value.parent, base).IsOk();
        }));
    // 머티리얼: 함수 인스턴스 호출, 가상 텍스처 노드, 텍스처 에셋을 가리키는 노드(클래스 불일치).
    REQUIRE(asset_test::WithBorrow<Material>(source, material, [&](Material& value) noexcept {
        material::FunctionCallProperties call(source.ObjectAllocator());
        call.materialFunction.assetId = asset_test::FixedId(InstanceIdValue);
        material::RuntimeVirtualTextureSampleProperties ground;
        ground.virtualTexture.assetId = asset_test::FixedId(NodeGroundIdValue);
        material::RuntimeVirtualTextureSampleProperties wrong;
        wrong.virtualTexture.assetId = asset_test::FixedId(BrickIdValue);
        value.graph.domain = source.Names()->TryIntern("Material").Value();
        return AddNode(env, value.graph, Guid{0x47, 1}, "Material.FunctionCall", call) &&
               AddNode(env, value.graph, Guid{0x47, 2}, "Material.RuntimeVirtualTextureSample",
                       ground) &&
               AddNode(env, value.graph, Guid{0x47, 3}, "Material.RuntimeVirtualTextureSample",
                       wrong);
    }));

    auto nodes = material::MaterialNodeLibrary::Get().Current();
    REQUIRE(nodes);
    const MaterialCookGatherContext gather{&source, access, &opener, nodes.Value().Get()};
    MaterialCookSources sources(env.allocator);
    REQUIRE(asset_test::WithBorrow<Material>(source, material, [&](Material& value) noexcept {
        return sources.Gather(gather, value.graph).IsOk();
    }));
    const material::MaterialGraphSnapshot* snapshot =
        sources.FindFunction(asset_test::FixedId(InstanceIdValue).value);
    REQUIRE(snapshot != nullptr);
    const Span<const Guid> none;
    const auto* groundOverride = material::FindMaterialFunctionParameterOverride(
        snapshot->overrides, groundId, none,
        material::MaterialParameterType::RuntimeVirtualTexture);
    REQUIRE(groundOverride != nullptr);
    CHECK(groundOverride->texture == asset_test::FixedId(OverrideGroundIdValue).value);
    CHECK(snapshot->overrides.Size() == 1);

    usize opened = 0;
    bool wrongClosed = false;
    for (const MaterialCookReference& reference : sources.References()) {
        if (reference.role != material::MaterialAssetReferenceRole::VirtualTexture) {
            continue;
        }

        if (reference.asset == asset_test::FixedId(BrickIdValue)) {
            wrongClosed = reference.object.IsNull();
        } else {
            opened += reference.object.IsNull() ? 0 : 1;
        }
    }

    CHECK(opened == 2);
    CHECK(wrongClosed);
    REQUIRE(sources.VirtualTextures().Size() == 2);
    CHECK(sources.VirtualTextures()[0].asset == asset_test::FixedId(NodeGroundIdValue).value);
    CHECK(sources.VirtualTextures()[0].content == VirtualTextureContent::WorldHeight);
    CHECK(sources.VirtualTextures()[1].asset == asset_test::FixedId(OverrideGroundIdValue).value);
    CHECK(sources.VirtualTextures()[1].content == VirtualTextureContent::BaseColorNormalSpecular);
    CHECK(sources.FindVirtualTexture(asset_test::FixedId(BrickIdValue).value) == nullptr);

    // 번역 키는 내용 종류를 담는다. 되돌리면 같은 키다.
    MaterialCookCatalog catalog(env.allocator, *source.Names());
    REQUIRE(catalog.Initialize());
    const auto keyOf = [&]() noexcept {
        auto result = Result<ContentHash>::Failure(ErrorCode::InvalidArgument);
        (void)asset_test::WithBorrow<Material>(source, material, [&](Material& value) noexcept {
            if (!sources.Gather(gather, value.graph)) {
                return false;
            }

            const material::MaterialTraitsDesc traits;
            MaterialTranslationKeyDesc desc;
            desc.catalog = &catalog;
            desc.registry = &source;
            desc.access = access;
            desc.root = &value.graph;
            desc.traits = &traits;
            desc.sources = &sources;
            result = ComputeMaterialTranslationKey(desc);
            return true;
        });
        return result;
    };
    auto heightKey = keyOf();
    REQUIRE(setContent(VirtualTextureContent::BaseColor));
    auto colorKey = keyOf();
    REQUIRE(setContent(VirtualTextureContent::WorldHeight));
    auto restored = keyOf();
    REQUIRE(heightKey);
    REQUIRE(colorKey);
    REQUIRE(restored);
    CHECK(!(heightKey.Value() == colorKey.Value()));
    CHECK(heightKey.Value() == restored.Value());

    // 동기화: 가상 텍스처 테이블은 AssetId 순 둘이고 텍스처 테이블에는 들지 않는다. 두 번째는
    // 바뀌지 않는다.
    bool changed = false;
    REQUIRE(SyncMaterialReferences(gather, material, changed));
    CHECK(changed);
    REQUIRE(SyncMaterialReferences(gather, material, changed));
    CHECK(!changed);
    REQUIRE(asset_test::WithBorrow<Material>(source, material, [&](Material& value) noexcept {
        return value.referencedVirtualTextures.Size() == 2 &&
               value.referencedVirtualTextures[0] == nodeGround &&
               value.referencedVirtualTextures[1] == overrideGround &&
               value.referencedTextures.IsEmpty() && value.referencedSparseVolumeTextures.IsEmpty();
    }));

    // 저장된 테이블을 지워도 같은 테이블을 다시 만든다.
    REQUIRE(asset_test::WithBorrow<Material>(source, material, [&](Material& value) noexcept {
        return source.ClearReferences(access, material, value.referencedVirtualTextures).IsOk();
    }));
    MaterialCookReferenceTables tables(env.allocator);
    REQUIRE(CollectMaterialReferenceTables(gather, material, &sources, tables));
    REQUIRE(tables.all.virtualTextures.Size() == 2);
    CHECK(tables.all.virtualTextures[0] == nodeGround);
    CHECK(tables.all.virtualTextures[1] == overrideGround);
    CHECK(tables.all.textures.IsEmpty());
}

// 번역 키의 가상 텍스처 위치(VirtualTexture 7.6절): 이름 있는 파라미터의 기본값을 내용 종류가 같은
// 다른 가상 텍스처로 바꾸면 키가 같고, 다르면 다르다. 이름 없는 파라미터와 파라미터가 아닌 노드의
// 참조는 AssetId가 키에 든다.
TEST(MaterialCook_VirtualTextureKeySites) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready());
    REQUIRE(RegisterMaterialTypes(env.modules));
    ObjectRegistry& source = *env.source;
    const ObjectAccessContext access = source.OwnerAccess();
    TestOpener opener(env.allocator);
    constexpr uint64 MaterialIdValue = 0xa60;
    constexpr uint64 GroundIdValue = 0xa61;
    constexpr uint64 TwinIdValue = 0xa62;
    constexpr uint64 HeightIdValue = 0xa63;
    constexpr Guid SampleNode{0x48, 1};
    RootRef<Package> packages[4];
    const ObjectHandle material = MakeAsset<Material>(env, MaterialIdValue, packages[0], opener);
    const ObjectHandle ground =
        MakeAsset<RuntimeVirtualTexture>(env, GroundIdValue, packages[1], opener);
    const ObjectHandle twin =
        MakeAsset<RuntimeVirtualTexture>(env, TwinIdValue, packages[2], opener);
    const ObjectHandle height =
        MakeAsset<RuntimeVirtualTexture>(env, HeightIdValue, packages[3], opener);
    REQUIRE(!material.IsNull() && !ground.IsNull() && !twin.IsNull() && !height.IsNull());
    REQUIRE(asset_test::WithBorrow<RuntimeVirtualTexture>(
        source, height, [](RuntimeVirtualTexture& value) noexcept {
            value.content = VirtualTextureContent::WorldHeight;
            return true;
        }));

    auto nodes = material::MaterialNodeLibrary::Get().Current();
    REQUIRE(nodes);
    const MaterialCookGatherContext gather{&source, access, &opener, nodes.Value().Get()};
    MaterialCookCatalog catalog(env.allocator, *source.Names());
    REQUIRE(catalog.Initialize());
    // 노드 하나인 그래프의 키다(그래프를 새로 만든다).
    const auto keyWith = [&](StringView type, const auto& properties) noexcept {
        auto result = Result<ContentHash>::Failure(ErrorCode::InvalidArgument);
        (void)asset_test::WithBorrow<Material>(source, material, [&](Material& value) noexcept {
            value.graph.graphs.Clear();
            value.graph.domain = source.Names()->TryIntern("Material").Value();
            MaterialCookSources sources(env.allocator);
            if (!AddNode(env, value.graph, SampleNode, type, properties) ||
                !sources.Gather(gather, value.graph)) {
                return false;
            }

            const material::MaterialTraitsDesc traits;
            MaterialTranslationKeyDesc desc;
            desc.catalog = &catalog;
            desc.registry = &source;
            desc.access = access;
            desc.root = &value.graph;
            desc.traits = &traits;
            desc.sources = &sources;
            result = ComputeMaterialTranslationKey(desc);
            return true;
        });
        return result;
    };
    const auto parameterKey = [&](uint64 asset, StringView name) noexcept {
        material::RuntimeVirtualTextureSampleParameterProperties properties;
        properties.virtualTexture.assetId = asset_test::FixedId(asset);
        properties.parameterId = Guid{0x7b, 1};
        if (!name.IsEmpty()) {
            properties.parameterName = source.Names()->TryIntern(name).Value();
        }

        return keyWith("Material.RuntimeVirtualTextureSampleParameter", properties);
    };
    const auto sampleKey = [&](uint64 asset) noexcept {
        material::RuntimeVirtualTextureSampleProperties properties;
        properties.virtualTexture.assetId = asset_test::FixedId(asset);
        return keyWith("Material.RuntimeVirtualTextureSample", properties);
    };

    auto named = parameterKey(GroundIdValue, "Ground");
    auto namedTwin = parameterKey(TwinIdValue, "Ground");
    auto namedHeight = parameterKey(HeightIdValue, "Ground");
    REQUIRE(named);
    REQUIRE(namedTwin);
    REQUIRE(namedHeight);
    CHECK(named.Value() == namedTwin.Value());
    CHECK(!(named.Value() == namedHeight.Value()));
    // 페이지 테이블의 방식도 셰이더를 바꾼다.
    const auto setTwinAdaptive = [&](bool isAdaptive) noexcept {
        return asset_test::WithBorrow<RuntimeVirtualTexture>(
            source, twin, [&](RuntimeVirtualTexture& value) noexcept {
                value.isAdaptive = isAdaptive;
                return true;
            });
    };
    REQUIRE(setTwinAdaptive(true));
    auto namedAdaptive = parameterKey(TwinIdValue, "Ground");
    REQUIRE(namedAdaptive && setTwinAdaptive(false));
    CHECK(!(named.Value() == namedAdaptive.Value()));

    auto unnamed = parameterKey(GroundIdValue, "");
    auto unnamedTwin = parameterKey(TwinIdValue, "");
    REQUIRE(unnamed);
    REQUIRE(unnamedTwin);
    CHECK(!(unnamed.Value() == unnamedTwin.Value()));

    auto sample = sampleKey(GroundIdValue);
    auto sampleTwin = sampleKey(TwinIdValue);
    REQUIRE(sample);
    REQUIRE(sampleTwin);
    CHECK(!(sample.Value() == sampleTwin.Value()));

    // 이름이 없어도, 파라미터가 아니어도 방식을 바꾸면 키가 다르다.
    REQUIRE(setTwinAdaptive(true));
    auto unnamedAdaptive = parameterKey(TwinIdValue, "");
    auto sampleAdaptive = sampleKey(TwinIdValue);
    REQUIRE(unnamedAdaptive);
    REQUIRE(sampleAdaptive);
    CHECK(!(unnamedTwin.Value() == unnamedAdaptive.Value()));
    CHECK(!(sampleTwin.Value() == sampleAdaptive.Value()));
}

} // namespace material_cook_sources_tests_file
