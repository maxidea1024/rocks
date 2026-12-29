#include "../Private/Functions/MaterialCallGuard.h"
#include "MaterialNodeAssetsTestBench.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <TestSupport/Test.h>
#include <VirtualTextureTypes/RuntimeVirtualTexture.generated.h>
#include <VirtualTextureTypes/RuntimeVirtualTexture.h>

// 에셋이 정하는 머티리얼 노드 속성의 시험이다(Docs/Design/MaterialEditor 9.2절 MEN7·MEN7a): 고른
// 에셋을 새 노드에 넣기(맞는 종류·모양·첫 것·읽지 못함), Details에서 에셋을 바꾼 뒤의 샘플러
// 종류와 함수 핀·연결. 명령은 문서에 실제로 적용해 본다.
#if ROCKS_WITH_EDITOR_DATA

namespace material_node_assets_tests_file {

using namespace material_node_assets_test;
using editor::MaterialCallGuard;

namespace {

bool SameRecord(const Array<uint8>& left, const Array<uint8>& right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index] != right[index]) {
            return false;
        }
    }

    return true;
}

} // namespace

// 고른 텍스처가 새 노드에 들어가고 샘플러 종류가 맞는다. 여럿이면 맞는 첫 것이고, 모양이 다른
// 텍스처·다른 형식·없는 에셋은 넣지 않는다.
TEST(MaterialNodeAssets_FillTexture) {
    NodeAssetsBench bench;
    REQUIRE(bench.ok);
    constexpr StringView Sample = "Material.TextureSample";
    const auto normal = bench.Look(
        Sample, "texture",
        bench.Filled(Sample, {FixedId(FirstFunctionId), FixedId(NormalTextureId)}).View());
    CHECK(normal.asset == FixedId(NormalTextureId) && normal.classIsTexture2D);
    CHECK(normal.sampler == static_cast<int64>(SamplerType::Normal));
    const auto mask =
        bench.Look(Sample, "texture",
                   bench.Filled(Sample, {FixedId(MaskTextureId), FixedId(NormalTextureId)}).View());
    CHECK(mask.asset == FixedId(MaskTextureId));
    CHECK(mask.sampler == static_cast<int64>(SamplerType::Masks));

    constexpr StringView Flat = "Material.TextureSampleParameter2D";
    constexpr StringView Cube = "Material.TextureSampleParameterCube";
    CHECK(SameRecord(bench.Filled(Flat, {FixedId(CubeTextureId), AssetId{}}), bench.Record(Flat)));
    CHECK(
        SameRecord(bench.Filled(Cube, {FixedId(NormalTextureId), AssetId{}}), bench.Record(Cube)));
    CHECK(bench
              .Look(Cube, "texture",
                    bench.Filled(Cube, {FixedId(NormalTextureId), FixedId(CubeTextureId)}).View())
              .asset == FixedId(CubeTextureId));
    CHECK(SameRecord(bench.Filled(Sample, {FixedId(FirstFunctionId), FixedId(AbsentAssetId)}),
                     bench.Record(Sample)));
    // 참조가 없는 노드는 그대로다.
    constexpr StringView Constant = "Material.Constant";
    CHECK(SameRecord(bench.Filled(Constant, {FixedId(NormalTextureId), AssetId{}}),
                     bench.Record(Constant)));
}

// render target은 차원이 같은 텍스처처럼 들어가고, 샘플러 종류는 형식이 정한다.
TEST(MaterialNodeAssets_FillRenderTarget) {
    NodeAssetsBench bench;
    REQUIRE(bench.ok);
    constexpr StringView Flat = "Material.TextureSampleParameter2D";
    constexpr StringView Cube = "Material.TextureSampleParameterCube";
    const auto linear =
        bench.Look(Flat, "texture", bench.Filled(Flat, {FixedId(RenderTargetId), {}}).View());
    CHECK(linear.asset == FixedId(RenderTargetId));
    CHECK(linear.sampler == static_cast<int64>(SamplerType::LinearColor));
    const auto srgb =
        bench.Look(Flat, "texture", bench.Filled(Flat, {FixedId(SrgbRenderTargetId), {}}).View());
    CHECK(srgb.asset == FixedId(SrgbRenderTargetId));
    CHECK(srgb.sampler == static_cast<int64>(SamplerType::Color));
    CHECK(SameRecord(bench.Filled(Cube, {FixedId(RenderTargetId), {}}), bench.Record(Cube)));
}

// 고른 함수(인스턴스는 부모)의 핀이 새 호출에 들어간다. 함수를 읽지 못하면 빈 노드다.
TEST(MaterialNodeAssets_FillFunction) {
    NodeAssetsBench bench;
    REQUIRE(bench.ok);
    constexpr StringView Call = "Material.FunctionCall";
    const Array<uint8> first = bench.CallRecord(FirstFunctionId);
    CHECK(bench.PinCount(first.View(), true) == 2 && bench.PinCount(first.View(), false) == 1);
    const Array<uint8> instance = bench.CallRecord(FunctionInstanceId);
    CHECK(bench.PinCount(instance.View(), true) == 2);
    CHECK(bench.PinCount(instance.View(), false) == 2);
    CHECK(bench.Look(Call, "materialFunction", instance.View()).asset ==
          FixedId(FunctionInstanceId));
    CHECK(SameRecord(bench.CallRecord(BrokenFunctionId), bench.Record(Call)));
    CHECK(SameRecord(bench.CallRecord(LooseInstanceId), bench.Record(Call)));
    CHECK(SameRecord(bench.CallRecord(ClashFunctionId), bench.Record(Call)));
}

// 함수 항목으로 만든 호출 노드는 고른 에셋이 아니라 그 함수를 부른다. 쓸 수 없으면 실패한다.
TEST(MaterialNodeAssets_FillItem) {
    NodeAssetsBench bench;
    REQUIRE(bench.ok);
    constexpr StringView Call = "Material.FunctionCall";
    const AssetId chosen[] = {FixedId(FirstFunctionId)};
    bench.browser.chosen = chosen;
    Array<uint8> properties = bench.Record(Call);
    REQUIRE(bench.FillNew(Call, FixedId(SecondFunctionId), properties));
    CHECK(bench.Look(Call, "materialFunction", properties.View()).asset ==
          FixedId(SecondFunctionId));
    CHECK(bench.PinCount(properties.View(), false) == 2);

    properties = bench.Record(Call);
    REQUIRE(bench.FillNew(Call, AssetId{}, properties));
    CHECK(bench.Look(Call, "materialFunction", properties.View()).asset ==
          FixedId(FirstFunctionId));

    properties = bench.Record(Call);
    for (const uint64 bad : {AbsentAssetId, BrokenFunctionId, NormalTextureId}) {
        CHECK(!bench.FillNew(Call, FixedId(bad), properties));
        CHECK(SameRecord(properties, bench.Record(Call)));
    }

    CHECK(!bench.FillNew("Material.TextureSample", FixedId(FirstFunctionId), properties));
    bench.browser.chosen = {};
}

// Details에서 텍스처를 바꾸면 샘플러 종류가 따라온다. 비우거나 읽지 못하면 그대로다.
TEST(MaterialNodeAssets_AdjustTexture) {
    NodeAssetsBench bench;
    REQUIRE(bench.ok);
    constexpr StringView Sample = "Material.TextureSample";
    constexpr Guid TextureNode{0x4e41, 14};
    GraphCommandList list(bench.env.allocator);
    REQUIRE(bench.AddNode(list, TextureNode, Sample, bench.Record(Sample)) && bench.Apply(list));
    const auto change = [&](AssetId asset, SamplerType expected) noexcept {
        const Guid nodes[] = {TextureNode};
        CHECK(bench.Change(nodes, "texture", asset));
        const auto seen = bench.Look(Sample, "texture", bench.Stored(TextureNode));
        CHECK(seen.asset == asset && seen.sampler == static_cast<int64>(expected));
    };
    change(FixedId(NormalTextureId), SamplerType::Normal);
    change(FixedId(MaskTextureId), SamplerType::Masks);
    change(AssetId{}, SamplerType::Masks);
    change(FixedId(AbsentAssetId), SamplerType::Masks);
}

// 가상 텍스처를 고르면 노드의 내용 종류와 adaptive가 따라온다(UE
// InitVirtualTextureDependentSettings). 비우거나 읽지 못하면 그대로다. 그래프에 놓으면 표본 노드가
// 생긴다.
TEST(MaterialNodeAssets_VirtualTexture) {
    NodeAssetsBench bench;
    REQUIRE(bench.ok && bench.MakeAsset<RuntimeVirtualTexture>("RVT_Ground", GroundTextureId) &&
            bench.MakeAsset<RuntimeVirtualTexture>("RVT_PlainGround", PlainGroundTextureId));
    REQUIRE(WithBorrow<RuntimeVirtualTexture>(
        bench.set->Registry(), RepresentativeOf(*bench.set, GroundTextureId),
        [](RuntimeVirtualTexture& value) noexcept {
            value.content = VirtualTextureContent::WorldHeight;
            value.isAdaptive = true;
            return true;
        }));

    constexpr StringView Sample = "Material.RuntimeVirtualTextureSample";
    constexpr StringView Parameter = "Material.RuntimeVirtualTextureSampleParameter";
    constexpr StringView Field = "virtualTexture";
    constexpr auto Height = static_cast<int64>(VirtualTextureContent::WorldHeight);
    for (const StringView type : {Sample, Parameter}) {
        const auto seen = bench.Look(
            type, Field,
            bench.Filled(type, {FixedId(NormalTextureId), FixedId(GroundTextureId)}).View());
        CHECK(seen.asset == FixedId(GroundTextureId) && seen.content == Height && seen.isAdaptive);
    }

    // 다른 에셋은 들어가지 않는다.
    CHECK(SameRecord(bench.Filled(Sample, {FixedId(NormalTextureId), {}}), bench.Record(Sample)));
    const auto dropped = bench.assets->DroppedNodeType(FixedId(GroundTextureId));
    CHECK(dropped && dropped.Value() == Sample);
    const auto takes = bench.assets->TakesTexture(bench.Intern(Sample), FixedId(GroundTextureId));
    CHECK(takes && takes.Value());
    const auto refuses = bench.assets->TakesTexture(bench.Intern(Sample), FixedId(NormalTextureId));
    CHECK(refuses && !refuses.Value());
    // 텍스처 메뉴는 가상 텍스처 노드를 다루지 않는다(UE와 같다).
    CHECK(!bench.assets->TakesTexture(bench.Intern(Sample)));

    constexpr Guid GroundNode{0x4e41, 17};
    GraphCommandList list(bench.env.allocator);
    REQUIRE(bench.AddNode(list, GroundNode, Sample, bench.Record(Sample)) && bench.Apply(list));
    const auto change = [&](AssetId asset, int64 content, bool isAdaptive) noexcept {
        const Guid nodes[] = {GroundNode};
        CHECK(bench.Change(nodes, Field, asset));
        const auto seen = bench.Look(Sample, Field, bench.Stored(GroundNode));
        CHECK(seen.asset == asset && seen.content == content && seen.isAdaptive == isAdaptive);
    };
    change(FixedId(GroundTextureId), Height, true);
    change(AssetId{}, Height, true);
    change(FixedId(AbsentAssetId), Height, true);
    change(FixedId(PlainGroundTextureId), static_cast<int64>(RuntimeVirtualTextureValues{}.content),
           false);
}

// 함수를 바꾸면 이름이 같은 핀의 연결이 새 핀으로 옮겨 가고 나머지는 끊긴다. 서로 이어진 두 호출을
// 한 번에 바꿔도 된다. 이름은 대소문자를 가리지 않는다.
TEST(MaterialNodeAssets_AdjustFunctionRelinks) {
    NodeAssetsBench bench;
    REQUIRE(bench.ok);
    const Name value = bench.Intern("Result");
    const Name sum = bench.Intern("A");
    REQUIRE(bench.EdgeCount() == 4);

    const Guid one[] = {CallNode};
    REQUIRE(bench.Change(one, "materialFunction", FixedId(SecondFunctionId)));
    CHECK(bench.EdgeCount() == 3);
    CHECK(bench.Has(ConstantNode, value, CallNode, bench.Pin(SecondA)));
    CHECK(bench.Has(CallNode, bench.Pin(SecondResult), NextCallNode, bench.Pin(FirstA)));
    CHECK(bench.PinCount(bench.Stored(CallNode), false) == 2);

    const Guid both[] = {CallNode, NextCallNode};
    REQUIRE(bench.Change(both, "materialFunction", FixedId(FunctionInstanceId)));
    CHECK(bench.EdgeCount() == 3);
    CHECK(bench.Has(CallNode, bench.Pin(SecondResult), NextCallNode, bench.Pin(SecondA)));
    CHECK(bench.Has(NextCallNode, bench.Pin(SecondResult), SumNode, sum));

    // 비우면 핀도 연결도 없다.
    const Guid next[] = {NextCallNode};
    REQUIRE(bench.Change(next, "materialFunction", AssetId{}));
    CHECK(bench.PinCount(bench.Stored(NextCallNode), true) == 0);
    CHECK(bench.EdgeCount() == 1);
}

// 새 함수에 이름이 같은 입력이 여럿이면 저마다 같은 이름의 첫 옛 입력의 연결을 받는다(UE와 같다).
TEST(MaterialNodeAssets_AdjustFunctionTwinInputs) {
    NodeAssetsBench bench;
    REQUIRE(bench.ok);
    const Name value = bench.Intern("Result");
    const Guid nodes[] = {CallNode};
    REQUIRE(bench.Change(nodes, "materialFunction", FixedId(TwinFunctionId)));
    CHECK(bench.EdgeCount() == 4);
    CHECK(bench.Has(ConstantNode, value, CallNode, bench.Pin(TwinA)));
    CHECK(bench.Has(ConstantNode, value, CallNode, bench.Pin(TwinOtherA)));
    CHECK(bench.Has(CallNode, bench.Pin(TwinResult), NextCallNode, bench.Pin(FirstA)));
}

// 연결의 다른 끝이 이제 없는 핀(고아 핀)이어도 함수를 바꿀 수 있고 그 연결도 옮겨 간다.
TEST(MaterialNodeAssets_AdjustFunctionKeepsRetainedPin) {
    NodeAssetsBench bench;
    REQUIRE(bench.ok);
    const Name gone = bench.Intern("Gone");
    GraphNode node(bench.env.allocator);
    node.id = RetainedNode;
    node.type = bench.Intern("Material.Add");
    node.typeSchemaVersion = 1;
    RetainedPin pin(bench.env.allocator);
    pin.key = gone;
    NodeLayout place(bench.env.allocator);
    place.node = RetainedNode;
    GraphCommandList list(bench.env.allocator);
    REQUIRE(node.properties.bytes.TryAppend(bench.Record("Material.Add").View()) &&
            node.retainedPins.TryPushBack(Move(pin)) &&
            list.InsertNode(NodeAssetsGraph, node, place) &&
            list.InsertEdge(NodeAssetsGraph, NodeAssetsBench::Edge(CallNode, bench.Pin(FirstResult),
                                                                   RetainedNode, gone)) &&
            bench.Apply(list));

    const Guid nodes[] = {CallNode};
    REQUIRE(bench.Change(nodes, "materialFunction", FixedId(SecondFunctionId)));
    CHECK(bench.Has(CallNode, bench.Pin(SecondResult), RetainedNode, gone));
    CHECK(!bench.Has(CallNode, bench.Pin(FirstResult), RetainedNode, gone));
    // 옮겨 간 뒤 호출 노드에는 옛 핀이 남지 않는다.
    const GraphReadView view = bench.mutator->View();
    const GraphNode* call = view.FindNode(*view.FindGraph(NodeAssetsGraph), CallNode);
    REQUIRE(call != nullptr);
    CHECK(call->retainedPins.IsEmpty());
}

// 함수를 읽지 못하면 편집을 거절하고 문서는 그대로다.
TEST(MaterialNodeAssets_AdjustFunctionRefuses) {
    NodeAssetsBench bench;
    REQUIRE(bench.ok);
    const Guid nodes[] = {CallNode};
    const uint64 before = bench.mutator->Revision();
    CHECK(!bench.Change(nodes, "materialFunction", FixedId(BrokenFunctionId)));
    CHECK(!bench.Change(nodes, "materialFunction", FixedId(AbsentAssetId)));
    CHECK(!bench.Change(nodes, "materialFunction", FixedId(LooseInstanceId)));
    CHECK(!bench.Change(nodes, "materialFunction", FixedId(ClashFunctionId)));
    CHECK(bench.mutator->Revision() == before && bench.EdgeCount() == 4);
}

// Layer Stack의 쓸 수 있는 함수를 바꾸면 입력도 같은 편집으로 바뀐다. 남은 입력의 연결은 그대로고,
// 없어진 입력의 연결은 끊긴다. 새 입력은 종류와 이름 순에 들어간다.
TEST(MaterialNodeAssets_AdjustLayerStackInputs) {
    NodeAssetsBench bench;
    REQUIRE(bench.ok);
    const uint64 first[] = {FirstFunctionId};
    const uint64 second[] = {SecondFunctionId};
    const uint64 broken[] = {SecondFunctionId, BrokenFunctionId};
    const StringView firstInputs[] = {"A", "B"};
    const StringView secondInputs[] = {"A", "C"};
    const StringView bothInputs[] = {"A", "B", "C"};
    const Name value = bench.Intern("Result");
    const Name a = bench.Intern("A (Vector3)");
    const Name b = bench.Intern("B (Vector3)");
    constexpr Guid stack{0x4e41, 16};
    GraphCommandList list(bench.env.allocator);
    REQUIRE(
        bench.AddNode(list, stack, "Material.LayerStack",
                      bench.StackRecord(first, {}, firstInputs)) &&
        list.InsertEdge(NodeAssetsGraph, NodeAssetsBench::Edge(ConstantNode, value, stack, a)) &&
        list.InsertEdge(NodeAssetsGraph, NodeAssetsBench::Edge(ConstantNode, value, stack, b)) &&
        bench.Apply(list));
    const usize edges = bench.EdgeCount();

    // 혼합으로 하나 더 고르면 새 입력이 더해진다. 겹치는 A는 하나다.
    REQUIRE(bench.ChangeRecord(stack, bench.StackRecord(first, second, firstInputs)));
    CHECK(bench.HasStackInputs(bench.Stored(stack), bothInputs));
    CHECK(bench.EdgeCount() == edges);

    REQUIRE(bench.ChangeRecord(stack, bench.StackRecord(second, {}, bothInputs)));
    CHECK(bench.HasStackInputs(bench.Stored(stack), secondInputs));
    CHECK(bench.Has(ConstantNode, value, stack, a) && !bench.Has(ConstantNode, value, stack, b));
    CHECK(bench.EdgeCount() == edges - 1);
    const GraphReadView view = bench.mutator->View();
    CHECK(view.FindNode(*view.FindGraph(NodeAssetsGraph), stack)->retainedPins.IsEmpty());

    // 읽지 못하는 함수를 고르면 입력을 그대로 둔다. 무엇이 없어졌는지 알 수 없다.
    REQUIRE(bench.ChangeRecord(stack, bench.StackRecord(broken, {}, secondInputs)));
    CHECK(bench.HasStackInputs(bench.Stored(stack), secondInputs));
    CHECK(bench.EdgeCount() == edges - 1);

    // 모두 비우면 입력도 연결도 없다.
    REQUIRE(bench.ChangeRecord(stack, bench.StackRecord({}, {}, secondInputs)));
    CHECK(bench.HasStackInputs(bench.Stored(stack), {}));
    CHECK(bench.EdgeCount() == edges - 2);
}

// 함수 창에서 그 함수에 닿는 함수를 Layer Stack의 쓸 수 있는 함수로 고를 수 없다.
TEST(MaterialNodeAssets_LayerStackRefusesCycles) {
    NodeAssetsBench bench;
    REQUIRE(bench.ok);
    MaterialCallGuard guard(bench.env.allocator,
                            MaterialNodeAssets::Sources{.packages = *bench.set,
                                                        .index = bench.project.index,
                                                        .catalog = bench.catalog.Catalog(),
                                                        .applied = &bench.applied,
                                                        .edited = FixedId(SecondFunctionId)},
                            bench.catalog.Registry());
    bench.assets->SetCallGuard(&guard);
    constexpr Guid stack{0x4e41, 16};
    GraphCommandList list(bench.env.allocator);
    REQUIRE(bench.AddNode(list, stack, "Material.LayerStack", bench.StackRecord({}, {}, {})) &&
            bench.Apply(list));
    // 부모가 고치는 함수인 인스턴스다.
    const uint64 instance[] = {FunctionInstanceId};
    const uint64 first[] = {FirstFunctionId};
    const StringView firstInputs[] = {"A", "B"};
    CHECK(bench.ChangeRecord(stack, bench.StackRecord(instance, {}, {})).Error() ==
          ErrorCode::DependencyFailed);
    CHECK(guard.TakeRefusal() && bench.HasStackInputs(bench.Stored(stack), {}));
    CHECK(bench.ChangeRecord(stack, bench.StackRecord(first, {}, {})));
    CHECK(!guard.TakeRefusal() && bench.HasStackInputs(bench.Stored(stack), firstInputs));
    bench.assets->SetCallGuard(nullptr);
}

} // namespace material_node_assets_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
