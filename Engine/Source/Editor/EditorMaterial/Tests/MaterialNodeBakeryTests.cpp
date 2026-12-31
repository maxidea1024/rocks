#include "../Private/Baking/MaterialNodeBakery.h"
#include "../Private/NodePreviews/MaterialNodePreviewBundles.h"
#include "MaterialNodeAssetsTestBench.h"
#include "MaterialNodeDrawingTestSupport.h"

#include <Base/Compiler.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <MaterialSchema/MaterialGraphTypes.h>
#include <TestSupport/Test.h>
#include <UiCore/Rendering/NullUiRenderer.h>

// 머티리얼을 그림으로 굽는 시험이다(Docs/Design/TextureGraph.ko.md 5.8절): 속성과 함수 출력 고르기,
// 준비를 기다리는 순서, 바뀐 에셋을 다시 굽기, 구울 수 없는 까닭.
#if ROCKS_WITH_EDITOR_DATA

namespace material_node_bakery_tests_file {

using namespace material_node_assets_test;
using namespace material_node_drawing_test;
using editor::MaterialBakeRequest;
using editor::MaterialNodeBakery;
using editor::MaterialNodePreviewBundles;

namespace {

constexpr uint64 BakedMaterialId = 4340;
constexpr uint64 EmptyMaterialId = 4341;
constexpr Guid BakedOutput{0x4e60, 1};
constexpr Guid BakedConstant{0x4e60, 2};
constexpr uint32 BakedSize = 4;

struct BakeryBench {
    BakeryBench() noexcept : renderer(nodes.env.allocator) {
        ok = Make();
    }

    ~BakeryBench() {
        bakery.Reset();
        bundles.Reset();
    }

    bool Make() noexcept {
        Allocator& allocator = nodes.env.allocator;
        if (!nodes.ok || !nodes.MakeAsset<Material>("M_Baked", BakedMaterialId) ||
            !nodes.MakeAsset<Material>("M_Empty", EmptyMaterialId) || !FillMaterial()) {
            return false;
        }

        auto hub = UniquePtr<MaterialNodePreviewBundles>::TryMake(
            allocator, allocator, table,
            MaterialNodePreviewBundles::IsAdopted::CreateLambda(
                [](uint64) noexcept { return true; }),
            MaterialNodePreviewBundles::Adoptions::CreateLambda(
                []() noexcept { return uint64{1}; }));
        auto access = SharedPtr<FakeNodeTextures>::TryMake(allocator, renderer);
        if (!hub || !access) {
            return false;
        }

        bundles = Move(hub.Value());
        auto made = SharedPtr<MaterialNodeBakery>::TryMake(
            allocator, allocator,
            MaterialNodeBakery::Args{.packages = *nodes.set,
                                     .catalog = nodes.catalog,
                                     .formatId = PictureFormat,
                                     .renderer = renderer,
                                     .bundles = *bundles,
                                     .textures =
                                         SharedPtr<MaterialNodeTextureAccess>(access.Value())});
        if (!made || !made.Value()->Initialize()) {
            return false;
        }

        bakery = Move(made.Value());
        return true;
    }

    // Constant를 결과 노드의 Roughness에 잇는다.
    bool FillMaterial() noexcept {
        return Edit([&](Graph& graph) noexcept {
            return AddNode(graph, BakedOutput, rocks::material::MaterialOutputNodeTypeName) &&
                   AddNode(graph, BakedConstant, "Material.Constant") &&
                   graph.edges
                       .TryPushBack(NodeAssetsBench::Edge(BakedConstant, nodes.Intern("Result"),
                                                          BakedOutput, nodes.Intern("Roughness")))
                       .IsOk();
        });
    }

    template <typename Change>
    bool Edit(Change&& change) noexcept {
        return WithBorrow<Material>(
                   nodes.set->Registry(), RepresentativeOf(*nodes.set, BakedMaterialId),
                   [&](Material& value) noexcept {
                       if (value.graph.graphs.IsEmpty()) {
                           Graph main(nodes.set->Registry().ObjectAllocator());
                           main.id = NodeAssetsGraph;
                           value.graph.domain = nodes.Intern(rocks::material::MaterialDomainName);
                           value.graph.mainGraph = NodeAssetsGraph;
                           if (!value.graph.graphs.TryPushBack(Move(main))) {
                               return false;
                           }
                       }

                       return change(value.graph.graphs[0]);
                   }) &&
               nodes.set->MarkDirty(FixedId(BakedMaterialId)).IsOk();
    }

    bool AddNode(Graph& graph, Guid id, StringView type) noexcept {
        GraphNode node(nodes.set->Registry().ObjectAllocator());
        node.id = id;
        node.type = nodes.Intern(type);
        node.typeSchemaVersion = 1;
        return node.properties.bytes.TryAppend(nodes.Record(type).View()) &&
               graph.nodes.TryPushBack(Move(node)).IsOk();
    }

    // 첫 함수의 출력에 Constant를 잇는다.
    bool WireFunction() noexcept {
        return WithBorrow<MaterialFunction>(
                   nodes.set->Registry(), RepresentativeOf(*nodes.set, FirstFunctionId),
                   [&](MaterialFunction& value) noexcept {
                       Graph& graph = value.graph.graphs[0];
                       return AddNode(graph, BakedConstant, "Material.Constant") &&
                              graph.edges
                                  .TryPushBack(
                                      NodeAssetsBench::Edge(BakedConstant, nodes.Intern("Result"),
                                                            FirstResult, nodes.Intern("A")))
                                  .IsOk();
                   }) &&
               nodes.set->MarkDirty(FixedId(FirstFunctionId)).IsOk();
    }

    static MaterialBakeRequest Request(uint64 asset, StringView attribute) noexcept {
        return {.asset = FixedId(asset),
                .attribute = attribute,
                .width = BakedSize,
                .height = BakedSize};
    }

    ErrorCode Bake(const MaterialBakeRequest& request) noexcept {
        const auto baked = bakery->Bake(request, colors);
        return baked ? ErrorCode::None : baked.Error();
    }

    // 번역하고 셰이더를 컴파일해 그림을 읽기까지 끝낸다.
    bool Finish() noexcept {
        bakery->Update();
        if (bundles->CanPublish()) {
            bundles->Publish();
        }

        const bool finished = FinishShaders(nodes.env.allocator, table);
        for (uint32 frame = 0; frame < 4; ++frame) {
            bakery->Update();
        }

        return finished;
    }

    bool IsFilled(const LinearColor& color) const noexcept {
        for (const LinearColor& each : colors) {
            if (!(each == color)) {
                return false;
            }
        }

        return colors.Size() == BakedSize * BakedSize;
    }

    NodeAssetsBench nodes;
    ui::NullUiRenderer renderer;
    shader::DevelopmentMaterialBundleTable table;
    UniquePtr<MaterialNodePreviewBundles> bundles;
    SharedPtr<MaterialNodeBakery> bakery;
    Array<LinearColor> colors{nodes.env.allocator};
    bool ok = false;
};

} // namespace

// 이은 속성은 그려서 읽고, 잇지 않은 속성은 핀의 값을 바로 준다. 그 뒤에는 그대로 다시 준다.
TEST(MaterialNodeBakery_BakesAttributes) {
    BakeryBench bench;
    REQUIRE(bench.ok);
    const LinearColor gray(0.25f, 0.25f, 0.25f, 1.0f);
    bench.renderer.SetMaterialValue(gray);
    const MaterialBakeRequest roughness = BakeryBench::Request(BakedMaterialId, "Roughness");
    CHECK(!bench.bakery->NeedsFrames());
    CHECK(bench.Bake(roughness) == ErrorCode::NotReady && bench.bakery->NeedsFrames());
    const uint64 before = bench.bakery->Revision();
    REQUIRE(bench.Finish());
    CHECK(bench.bakery->Revision() != before && !bench.bakery->NeedsFrames());
    CHECK(bench.Bake(roughness) == ErrorCode::None && bench.IsFilled(gray));
    // 다 구우면 렌더러의 것을 놓는다.
    CHECK(bench.renderer.LiveMaterials() == 0);

    const uint64 requests = bench.renderer.Statistics().materialValueRequests;
    const MaterialBakeRequest metallic = BakeryBench::Request(BakedMaterialId, "Metallic");
    CHECK(bench.Bake(metallic) == ErrorCode::NotReady);
    bench.bakery->Update();
    CHECK(bench.Bake(metallic) == ErrorCode::None);
    CHECK(bench.IsFilled(LinearColor(0.0f, 0.0f, 0.0f, 1.0f)));
    // 잇지 않은 노멀은 평평한 노멀 맵 색이다.
    const MaterialBakeRequest normal = BakeryBench::Request(BakedMaterialId, "Normal");
    CHECK(bench.Bake(normal) == ErrorCode::NotReady);
    bench.bakery->Update();
    CHECK(bench.Bake(normal) == ErrorCode::None);
    CHECK(bench.IsFilled(LinearColor(0.5f, 0.5f, 1.0f, 1.0f)));
    CHECK(bench.renderer.Statistics().materialValueRequests == requests);
    CHECK(bench.bakery->EntryCount() == 3);

    bench.bakery->Stop();
    CHECK(bench.Bake(roughness) == ErrorCode::NotFound && !bench.bakery->NeedsFrames());
}

// 머티리얼을 고치면 다시 굽는다. 함수는 출력 번호로 고르고 번호가 크면 마지막이다.
TEST(MaterialNodeBakery_FollowsAssets) {
    BakeryBench bench;
    REQUIRE(bench.ok && bench.WireFunction());
    const LinearColor first(0.25f, 0.25f, 0.25f, 1.0f);
    const LinearColor second(0.5f, 0.5f, 0.5f, 1.0f);
    bench.renderer.SetMaterialValue(first);
    const MaterialBakeRequest roughness = BakeryBench::Request(BakedMaterialId, "Roughness");
    CHECK(bench.Bake(roughness) == ErrorCode::NotReady);
    REQUIRE(bench.Finish());
    CHECK(bench.Bake(roughness) == ErrorCode::None && bench.IsFilled(first));

    bench.renderer.SetMaterialValue(second);
    REQUIRE(bench.Edit([](Graph&) noexcept { return true; }));
    const uint64 before = bench.bakery->Revision();
    CHECK(bench.bakery->NeedsFrames());
    bench.bakery->Update();
    CHECK(bench.bakery->Revision() != before && bench.Bake(roughness) == ErrorCode::NotReady);
    REQUIRE(bench.Finish());
    CHECK(bench.Bake(roughness) == ErrorCode::None && bench.IsFilled(second));

    MaterialBakeRequest function = BakeryBench::Request(FirstFunctionId, {});
    function.output = 7;
    CHECK(bench.Bake(function) == ErrorCode::NotReady);
    REQUIRE(bench.Finish());
    CHECK(bench.Bake(function) == ErrorCode::None && bench.IsFilled(second));
}

// 구울 수 없으면 까닭을 준다. 잘못된 부탁은 바로 거절한다.
TEST(MaterialNodeBakery_SaysWhy) {
    BakeryBench bench;
    REQUIRE(bench.ok);
    const MaterialBakeRequest empty = BakeryBench::Request(EmptyMaterialId, "BaseColor");
    CHECK(bench.Bake(empty) == ErrorCode::NotReady && bench.bakery->Problem().IsEmpty());
    bench.bakery->Update();
    CHECK(bench.Bake(empty) == ErrorCode::Unsupported && !bench.bakery->Problem().IsEmpty());

    const MaterialBakeRequest absent = BakeryBench::Request(AbsentAssetId, "BaseColor");
    CHECK(bench.Bake(absent) == ErrorCode::NotReady);
    bench.bakery->Update();
    const ErrorCode missing = bench.Bake(absent);
    CHECK(missing != ErrorCode::None && missing != ErrorCode::NotReady);
    CHECK(bench.bakery->Problem().IsEmpty());

    MaterialBakeRequest wrong = empty;
    wrong.width = 0;
    CHECK(bench.Bake(wrong) == ErrorCode::InvalidArgument);
    wrong = empty;
    wrong.asset = {};
    CHECK(bench.Bake(wrong) == ErrorCode::InvalidArgument);

    // 컴파일하지 못해도 기다리지 않는다.
    const MaterialBakeRequest roughness = BakeryBench::Request(BakedMaterialId, "Roughness");
    bench.renderer.SetMaterialValue(LinearColor::White(), ErrorCode::CorruptData);
    CHECK(bench.Bake(roughness) == ErrorCode::NotReady);
    REQUIRE(bench.Finish());
    CHECK(bench.Bake(roughness) == ErrorCode::CorruptData);
}

} // namespace material_node_bakery_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
