#include "MaterialCookProcessorTestSupport.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Font/Font.generated.h>
#include <Font/Font.h>
#include <MaterialCook/MaterialCookSources.h>
#include <MaterialCook/MaterialInstanceParameterList.h>
#include <MaterialCook/MaterialInstanceParameterWrite.h>
#include <MaterialCook/MaterialTranslationKey.h>
#include <MaterialCook/MaterialUsedTextures.h>
#include <MaterialSchema/Nodes/Font/FontSampleParameterProperties.generated.h>
#include <MaterialSchema/Nodes/Font/FontSampleParameterProperties.h>
#include <MaterialSchema/Nodes/Font/FontSampleProperties.generated.h>
#include <MaterialSchema/Nodes/Font/FontSampleProperties.h>

// 글꼴 노드의 쿠킹 시험이다(Docs/Design/MaterialSystem 6.15절 2·5항): 쿠킹 표의 글꼴 파라미터가
// 고른 페이지의 텍스처를 가리키고 다른 페이지는 들지 않는지, 번역 키가 페이지 번호와 페이지
// 텍스처의 설정을 담는지, 함수 인스턴스의 글꼴 값과 쓰는 텍스처 목록이 페이지로 풀리는지 본다.
namespace rocks::material_cook_test {

#if ROCKS_WITH_EDITOR_DATA
namespace {

constexpr uint64 CaptionFontIdValue = 0xb40;
constexpr uint64 FirstPageIdValue = 0xb41;
constexpr uint64 SecondPageIdValue = 0xb42;
constexpr uint64 CaptionChildIdValue = 0xb43;
constexpr uint64 CaptionFunctionIdValue = 0xb44;
constexpr uint64 CaptionFunctionChildIdValue = 0xb45;
constexpr usize FontAssets = 6;
constexpr Guid CaptionNodeId{0x15, 1};
constexpr Guid CaptionId{0x67, 51};
// 글꼴의 페이지 수를 넘는 번호다.
constexpr int32 OutsidePage = 5;

// 페이지 둘인 글꼴, 인스턴스, 함수와 함수 인스턴스를 더한 장면이다. 머티리얼의 Emissive는 글꼴
// 파라미터 Caption이다.
struct FontScene : ProcessorScene {
    FontScene() noexcept : catalog(env.allocator, *env.source->Names()), used(env.allocator) {
        ready = ready && catalog.Initialize().IsOk() && Add<Texture2D>(FirstPageIdValue, first) &&
                Add<Texture2D>(SecondPageIdValue, second) && Add<Font>(CaptionFontIdValue, font) &&
                Add<MaterialInstance>(CaptionChildIdValue, child) &&
                Add<MaterialFunction>(CaptionFunctionIdValue, function) &&
                Add<MaterialFunctionInstance>(CaptionFunctionChildIdValue, functionChild) &&
                FillFont() && SetParent() && SampleFont(0) && Sync();
    }

    template <typename T>
    bool Add(uint64 id, ObjectHandle& out) noexcept {
        ObjectRegistry& registry = *env.source;
        auto made = NewPackage(registry, registry.OwnerAccess(), asset_test::FixedId(id),
                               PackageKind::Editor);
        if (!made) {
            return false;
        }

        owned[count] = Move(made.Value());
        const ObjectHandle package = owned[count++].Handle();
        out = asset_test::Make<T>(registry, GeneratedType<T>::Id(), package, "");
        return opener.Add(asset_test::FixedId(id), package) && !out.IsNull();
    }

    bool FillFont() noexcept {
        ObjectRegistry& registry = *env.source;
        const ObjectAccessContext access = registry.OwnerAccess();
        return asset_test::WithBorrow<Font>(registry, font, [&](Font& value) noexcept {
            value.cacheType = FontCacheType::Prebaked;
            return registry.AddReference(access, font, value.prebaked.pages, first).IsOk() &&
                   registry.AddReference(access, font, value.prebaked.pages, second).IsOk();
        });
    }

    bool SetParent() noexcept {
        ObjectRegistry& registry = *env.source;
        const ObjectAccessContext access = registry.OwnerAccess();
        return asset_test::WithBorrow<MaterialInstance>(
                   registry, child,
                   [&](MaterialInstance& value) noexcept {
                       return registry.SetReference(access, child, value.parent, material).IsOk();
                   }) &&
               asset_test::WithBorrow<MaterialFunctionInstance>(
                   registry, functionChild, [&](MaterialFunctionInstance& value) noexcept {
                       return registry.SetReference(access, functionChild, value.parent, function)
                           .IsOk();
                   });
    }

    material::FontSampleParameterProperties Caption(int32 page) noexcept {
        material::FontSampleParameterProperties properties;
        properties.font.assetId = asset_test::FixedId(CaptionFontIdValue);
        properties.fontTexturePage = page;
        properties.parameterName = env.source->Names()->TryIntern("Caption").Value();
        properties.parameterId = CaptionId;
        return properties;
    }

    // Emissive를 글꼴 파라미터의 page번 페이지로 바꾼다. 다시 부르면 번호만 바꾼다.
    bool SampleFont(int32 page) noexcept {
        ObjectRegistry& registry = *env.source;
        return asset_test::WithBorrow<Material>(registry, material, [&](Material& value) noexcept {
            const material::FontSampleParameterProperties properties = Caption(page);
            for (nodegraph::GraphNode& node : value.graph.graphs[0].nodes) {
                if (node.id == CaptionNodeId) {
                    node.properties.bytes.Clear();
                    return Save(properties, node.properties.bytes);
                }
            }

            auto pin = registry.Names()->TryIntern("Result");
            if (!pin ||
                !AddNode(value.graph, CaptionNodeId, "Material.FontSampleParameter", &properties)) {
                return false;
            }

            for (nodegraph::GraphEdge& edge : value.graph.graphs[0].edges) {
                if (edge.toNode == UnlitNodeId) {
                    edge.fromNode = CaptionNodeId;
                    edge.fromPin = pin.Value();
                    return true;
                }
            }

            return false;
        });
    }

    // 함수 본문 Caption(page 0) → 출력이다. 머티리얼의 Emissive를 함수 인스턴스의 호출로 바꾼다.
    bool CallFont() noexcept {
        ObjectRegistry& registry = *env.source;
        NamePool& names = *registry.Names();
        const bool built = asset_test::WithBorrow<MaterialFunction>(
            registry, function, [&](MaterialFunction& value) noexcept {
                value.graph.domain = names.TryIntern("MaterialFunction").Value();
                value.graph.mainGraph = FunctionGraphId;
                nodegraph::Graph main(registry.ObjectAllocator());
                main.id = FunctionGraphId;
                const material::FontSampleParameterProperties caption = Caption(0);
                material::FunctionOutputProperties output(registry.ObjectAllocator());
                output.outputName = names.TryIntern("Result").Value();
                output.id = FunctionOutputId;
                return value.graph.graphs.TryPushBack(Move(main)).IsOk() &&
                       AddNode(value.graph, InnerNodeId, "Material.FontSampleParameter",
                               &caption) &&
                       AddNode(value.graph, FunctionOutputNodeId, "Material.FunctionOutput",
                               &output) &&
                       Connect(value.graph, InnerNodeId, "Result", FunctionOutputNodeId, "A");
            });
        auto pin = material::MaterialGuidPinKey(names, "P_", FunctionOutputId);
        return built && pin &&
               asset_test::WithBorrow<Material>(registry, material, [&](Material& value) noexcept {
                   material::FunctionCallProperties call(registry.ObjectAllocator());
                   call.materialFunction.assetId = asset_test::FixedId(CaptionFunctionChildIdValue);
                   material::FunctionCallOutput output;
                   output.id = FunctionOutputId;
                   output.outputName = names.TryIntern("Result").Value();
                   if (!call.outputs.TryPushBack(output) ||
                       !AddNode(value.graph, CallNodeId, "Material.FunctionCall", &call)) {
                       return false;
                   }

                   for (nodegraph::GraphEdge& edge : value.graph.graphs[0].edges) {
                       if (edge.toNode == UnlitNodeId) {
                           edge.fromNode = CallNodeId;
                           edge.fromPin = pin.Value();
                           return true;
                       }
                   }

                   return false;
               });
    }

    // 인스턴스나 함수 인스턴스(T)의 글꼴 override를 하나로 바꾼다. owner는 파라미터를 가진
    // 에셋이다.
    template <typename T>
    bool OverrideFont(ObjectHandle target, uint64 owner, int32 page) noexcept {
        ObjectRegistry& registry = *env.source;
        const ObjectAccessContext access = registry.OwnerAccess();
        return asset_test::WithBorrow<T>(registry, target, [&](T& value) noexcept {
            if (!registry.ClearElements(access, target, value.fontOverrides)) {
                return false;
            }

            auto index = registry.AddElement(access, target, value.fontOverrides);
            if (!index) {
                return false;
            }

            FontParameterOverride& item = value.fontOverrides[index.Value()];
            item.key.ownerAssetId = asset_test::FixedId(owner);
            item.key.parameterId = CaptionId;
            item.page = page;
            return registry
                .SetElementReference(access, target, value.fontOverrides, index.Value(), item.font,
                                     font)
                .IsOk();
        });
    }

    // 지금 머티리얼의 번역 키다.
    Result<ContentHash> Key() noexcept {
        auto result = Result<ContentHash>::Failure(ErrorCode::InvalidArgument);
        ObjectRegistry& registry = *env.source;
        (void)asset_test::WithBorrow<Material>(registry, material, [&](Material& value) noexcept {
            MaterialCookSources sources(env.allocator);
            if (!sources.Gather(Gather(), value.graph)) {
                return false;
            }

            const material::MaterialTraitsDesc traits;
            MaterialTranslationKeyDesc desc;
            desc.catalog = &catalog;
            desc.registry = &registry;
            desc.access = registry.OwnerAccess();
            desc.root = &value.graph;
            desc.traits = &traits;
            desc.sources = &sources;
            result = ComputeMaterialTranslationKey(desc);
            return true;
        });
        return result;
    }

    MaterialCookGatherContext Gather() noexcept {
        return MaterialCookGatherContext{env.source.Get(), env.source->OwnerAccess(), &opener,
                                         &catalog.Nodes()};
    }

    // target이 쓰는 텍스처가 texture 하나인가다.
    bool UsesOnly(ObjectHandle target, ObjectHandle texture) noexcept {
        auto collected = CollectMaterialUsedTextures(Gather(), catalog.Catalog(), target, used);
        return collected && collected.Value() && used.Size() == 1 && used[0] == texture;
    }

    // 쿠킹한 머티리얼을 페이지·벽돌 텍스처와 함께 쿠킹 로드해 body(머티리얼, 글꼴 파라미터의
    // 텍스처 AssetId)를 부른다. 로드하지 못하거나 글꼴 파라미터가 하나가 아니면 거짓이다.
    template <typename Body>
    bool WithCooked(const CookOut& out, Body&& body) noexcept {
        const struct {
            ObjectHandle package;
            uint64 id;
        } textures[] = {{packages[1].Handle(), BrickIdValue},
                        {owned[0].Handle(), FirstPageIdValue},
                        {owned[1].Handle(), SecondPageIdValue}};
        constexpr usize FileCount = 4;
        Array<uint8> files[FileCount] = {asset_test::Copy(env.allocator, out.sink.Bytes()),
                                         Array<uint8>(env.allocator), Array<uint8>(env.allocator),
                                         Array<uint8>(env.allocator)};
        for (usize index = 0; index + 1 < FileCount; ++index) {
            DefaultCookProcessor processor;
            CookOut cooked(env.allocator);
            CookContext context = Context(textures[index].package, textures[index].id, cooked);
            if (!processor.Cook(context)) {
                return false;
            }

            files[index + 1] = asset_test::Copy(env.allocator, cooked.sink.Bytes());
        }

        RootRef<Object> loaded[FileCount];
        ObjectHandle handles[FileCount];
        if (!asset_test::LoadAll(env, *env.target, files, PackageKind::Cooked, nullptr, loaded,
                                 handles)) {
            return false;
        }

        const ObjectAccessContext access = env.target->OwnerAccess();
        auto found = env.target->FindObject(access, handles[0], StringView());
        const Material* value =
            found ? asset_test::Pointer<Material>(*env.target, found.Value()) : nullptr;
        if (value == nullptr) {
            return false;
        }

        const material::MaterialParameterInfo* caption = nullptr;
        for (const material::MaterialParameterInfo& parameter : value->parameters) {
            if (parameter.isFont) {
                if (caption != nullptr) {
                    return false;
                }

                caption = &parameter;
            }
        }

        if (caption == nullptr || caption->texture >= value->referencedTextures.Size()) {
            return false;
        }

        const ObjectHandle texture = value->referencedTextures[caption->texture];
        for (usize index = 0; index + 1 < FileCount; ++index) {
            auto page = env.target->FindObject(access, handles[index + 1], StringView());
            if (page && page.Value() == texture) {
                body(*value, *caption, asset_test::FixedId(textures[index].id));
                return true;
            }
        }

        return false;
    }

    MaterialCookCatalog catalog;
    Array<ObjectHandle> used;
    RootRef<Package> owned[FontAssets];
    usize count = 0;
    ObjectHandle first{};
    ObjectHandle second{};
    ObjectHandle font{};
    ObjectHandle child{};
    ObjectHandle function{};
    ObjectHandle functionChild{};
};

} // namespace

// 쿠킹 표의 글꼴 파라미터는 고른 페이지의 텍스처를 가리키는 Texture 항목이다. 고르지 않은 페이지는
// 쿠킹한 머티리얼이 가리키지 않는다.
TEST(MaterialCook_FontParameterTable) {
    FontScene scene;
    REQUIRE(scene.ready);
    const struct {
        int32 page;
        uint64 chosen;
        uint64 other;
    } cases[] = {{0, FirstPageIdValue, SecondPageIdValue},
                 {1, SecondPageIdValue, FirstPageIdValue}};
    for (const auto& testCase : cases) {
        REQUIRE(scene.SampleFont(testCase.page) && scene.Sync());
        CookOut out(scene.env.allocator);
        REQUIRE(scene.Cook(out));
        CHECK(out.warnings.IsEmpty());
        const bool loaded = scene.WithCooked(
            out, [&](const Material& value, const material::MaterialParameterInfo& caption,
                     AssetId texture) noexcept {
                CHECK(texture == asset_test::FixedId(testCase.chosen));
                CHECK(caption.type == material::MaterialParameterType::Texture);
                CHECK(caption.key.parameterId == CaptionId);
                CHECK(material::ValidateMaterialParameterTable(value.parameters.View()));
            });
        CHECK(loaded);
        auto contents = ReadPackage(scene.env.allocator, out.sink.Bytes(),
                                    asset_test::LoadOptions(PackageKind::Cooked).read);
        REQUIRE(contents);
        for (const PackageDependencyEntry& entry : contents.Value().dependencies) {
            CHECK(!(entry.asset == asset_test::FixedId(testCase.other)));
        }
    }
}

// 닿는 글꼴 노드가 없는 페이지를 고르면 쿠킹이 실패한다.
TEST(MaterialCook_FontPageOutsideFails) {
    FontScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.SampleFont(OutsidePage) && scene.Sync());
    CookOut out(scene.env.allocator);
    CHECK(!scene.Cook(out));
    CHECK(out.failure.code != AssetDiagnosticCode::None);
}

// 번역 키는 페이지 번호와 고른 페이지 텍스처의 압축·sRGB를 담는다. 고르지 않은 페이지의 설정은
// 담지 않는다.
TEST(MaterialCook_FontTranslationKey) {
    FontScene scene;
    REQUIRE(scene.ready);
    const auto key = [&](ContentHash& out) noexcept {
        auto made = scene.Key();
        if (!made) {
            return false;
        }

        out = made.Value();
        return true;
    };
    const auto setPage = [&](ObjectHandle page, TextureCompressionSettings compression,
                             uint8 srgb) noexcept {
        return asset_test::WithBorrow<Texture2D>(*scene.env.source, page,
                                                 [&](Texture2D& value) noexcept {
                                                     value.compressionSettings = compression;
                                                     value.srgb = srgb;
                                                     return true;
                                                 });
    };
    ContentHash base;
    REQUIRE(setPage(scene.first, TextureCompressionSettings::Default, 1));
    REQUIRE(setPage(scene.second, TextureCompressionSettings::Default, 1));
    REQUIRE(key(base));
    ContentHash again;
    REQUIRE(key(again));
    CHECK(again == base);

    ContentHash changed;
    REQUIRE(scene.SampleFont(1) && key(changed));
    CHECK(!(changed == base));
    REQUIRE(scene.SampleFont(0) && key(changed));
    CHECK(changed == base);

    REQUIRE(setPage(scene.first, TextureCompressionSettings::DistanceFieldFont, 1));
    ContentHash compressed;
    REQUIRE(key(compressed));
    CHECK(!(compressed == base));
    REQUIRE(setPage(scene.first, TextureCompressionSettings::Default, 0));
    ContentHash linear;
    REQUIRE(key(linear));
    CHECK(!(linear == base) && !(linear == compressed));
    REQUIRE(setPage(scene.first, TextureCompressionSettings::Default, 1));
    REQUIRE(setPage(scene.second, TextureCompressionSettings::DistanceFieldFont, 0));
    REQUIRE(key(changed));
    CHECK(changed == base);
}

// 함수 인스턴스의 글꼴 값은 그 페이지의 텍스처로 쿠킹되고 키를 바꾼다. 페이지가 잘못된 값은 그
// 파라미터가 닿을 때만 실패한다.
TEST(MaterialCook_FontFunctionInstance) {
    FontScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.CallFont() && scene.Sync());
    auto plain = scene.Key();
    REQUIRE(plain);
    REQUIRE(scene.OverrideFont<MaterialFunctionInstance>(scene.functionChild,
                                                         CaptionFunctionIdValue, 1));
    REQUIRE(scene.Sync());
    auto replaced = scene.Key();
    REQUIRE(replaced);
    CHECK(!(replaced.Value() == plain.Value()));
    CookOut out(scene.env.allocator);
    REQUIRE(scene.Cook(out));
    CHECK(scene.WithCooked(out, [&](const Material&, const material::MaterialParameterInfo&,
                                    AssetId texture) noexcept {
        CHECK(texture == asset_test::FixedId(SecondPageIdValue));
    }));

    REQUIRE(scene.OverrideFont<MaterialFunctionInstance>(scene.functionChild,
                                                         CaptionFunctionIdValue, OutsidePage));
    REQUIRE(scene.Sync());
    CookOut failed(scene.env.allocator);
    CHECK(!scene.Cook(failed));

    // Emissive를 머티리얼의 글꼴 노드로 되돌리면 호출은 닿지 않는다.
    ObjectRegistry& registry = *scene.env.source;
    REQUIRE(
        asset_test::WithBorrow<Material>(registry, scene.material, [&](Material& value) noexcept {
            for (nodegraph::GraphEdge& edge : value.graph.graphs[0].edges) {
                if (edge.toNode == UnlitNodeId) {
                    edge.fromNode = CaptionNodeId;
                    edge.fromPin = registry.Names()->TryIntern("Result").Value();
                    return true;
                }
            }

            return false;
        }));
    REQUIRE(scene.Sync());
    CookOut dead(scene.env.allocator);
    CHECK(scene.Cook(dead));
}

// 쓰는 텍스처: 머티리얼은 기본 페이지이고, 인스턴스는 글꼴 override가 고른 페이지다. 쓸 수 없는
// 페이지는 부모 값이다.
TEST(MaterialCook_FontUsedTextures) {
    FontScene scene;
    REQUIRE(scene.ready);
    CHECK(scene.UsesOnly(scene.material, scene.first));
    CHECK(scene.UsesOnly(scene.child, scene.first));
    REQUIRE(scene.OverrideFont<MaterialInstance>(scene.child, MaterialIdValue, 1));
    CHECK(scene.UsesOnly(scene.child, scene.second));
    CHECK(scene.UsesOnly(scene.material, scene.first));
    REQUIRE(scene.OverrideFont<MaterialInstance>(scene.child, MaterialIdValue, OutsidePage));
    CHECK(scene.UsesOnly(scene.child, scene.first));
}

// 인스턴스 편집기가 쓰는 글꼴 override: 글꼴과 페이지가 한 항목에 들어가고, 쓸 수 없는 페이지는
// 부모의 값으로 읽힌다. 같은 값은 바뀐 것이 없고, 글꼴이 아닌 에셋은 아무것도 넣지 않는다.
TEST(MaterialInstanceParameterWrite_Font) {
    FontScene scene;
    REQUIRE(scene.ready);
    ObjectRegistry& registry = *scene.env.source;
    const ObjectAccessContext access = registry.OwnerAccess();
    const MaterialCookGatherContext gather{&registry, access, &scene.opener,
                                           &scene.catalog.Nodes()};
    Array<MaterialInstanceParameter> found(scene.env.allocator);
    REQUIRE(ListMaterialInstanceParameters(gather, scene.catalog, nullptr, scene.child, found));
    const MaterialInstanceParameter* caption = nullptr;
    for (const MaterialInstanceParameter& item : found) {
        caption = item.key.parameterId == CaptionId ? &item : caption;
    }

    REQUIRE(caption != nullptr);
    CHECK(caption->type == material::MaterialParameterType::Font);
    const Guid fontId = asset_test::FixedId(CaptionFontIdValue).value;
    MaterialParameterValue chosen;
    chosen.asset = fontId;
    chosen.fontPage = 1;
    auto changed =
        SetMaterialParameterOverride(registry, access, scene.child, *caption, chosen, scene.first);
    CHECK((!changed && changed.Error() == ErrorCode::TypeMismatch));
    const auto isStored = [&](int32 page) noexcept {
        return asset_test::WithBorrow<MaterialInstance>(
            registry, scene.child, [&](MaterialInstance& value) noexcept {
                return value.fontOverrides.Size() == 1 &&
                       value.fontOverrides[0].font.Handle() == scene.font &&
                       value.fontOverrides[0].page == page;
            });
    };
    CHECK(!isStored(1));
    for (const bool isFirst : {true, false}) {
        changed = SetMaterialParameterOverride(registry, access, scene.child, *caption, chosen,
                                               scene.font);
        CHECK((changed && changed.Value() == isFirst));
        CHECK(isStored(1));
    }

    MaterialParameterValue value;
    REQUIRE(ReadMaterialParameterValue(registry, access, scene.child, *caption, value));
    CHECK((value.asset == fontId && value.fontPage == 1));
    chosen.fontPage = OutsidePage;
    changed =
        SetMaterialParameterOverride(registry, access, scene.child, *caption, chosen, scene.font);
    CHECK((changed && changed.Value()));
    CHECK(isStored(OutsidePage));
    REQUIRE(ReadMaterialParameterValue(registry, access, scene.child, *caption, value));
    CHECK((value.asset == fontId && value.fontPage == 0));
    changed = ClearMaterialParameterOverride(registry, access, scene.child, *caption);
    CHECK((changed && changed.Value()));
    CHECK(asset_test::WithBorrow<MaterialInstance>(
        registry, scene.child,
        [](MaterialInstance& instance) noexcept { return instance.fontOverrides.IsEmpty(); }));
}
#endif

} // namespace rocks::material_cook_test
