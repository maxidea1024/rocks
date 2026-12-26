#include "../../GraphView/Tests/GraphViewTestShaper.h"
#include "../Private/Functions/MaterialCallGuard.h"
#include "../Private/GraphTools/MaterialAssetDropTarget.h"
#include "MaterialGraphToolsTestBench.h"

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <EditorFramework/DragDrop/AssetDragOperation.h>
#include <TestSupport/Test.h>
#include <UiCore/DragEvent.h>

// 에셋을 머티리얼 그래프에 끌어 놓기의 시험이다(Docs/Design/MaterialEditor 15.9절): 에셋마다의
// 노드와 자리, 한 번의 undo, 노드의 텍스처 바꾸기, 받지 않는 까닭, 도는 호출, 멈춘 뒤.
#if ROCKS_WITH_EDITOR_DATA

namespace material_asset_drop_target_tests_file {

using namespace material_graph_tools_test;
using editor::AssetDragItem;
using editor::AssetDragOperation;
using editor::GraphDropSpot;
using editor::MaterialAssetDropArgs;
using editor::MaterialAssetDropTarget;
using editor::MaterialCallGuard;

namespace {

constexpr StringView DropCallType = "Material.FunctionCall";
// 새 노드는 격자에 맞춰 놓인다. 놓은 점도 격자 위에 둔다.
constexpr Vec2 DropPoint{96.0f, 64.0f};

struct DropBench {
    DropBench() noexcept
        : placed(tools.nodes.env.allocator), target(tools.nodes.env.allocator),
          guard(tools.nodes.env.allocator,
                MaterialNodeAssets::Sources{.packages = *tools.nodes.set,
                                            .index = tools.nodes.project.index,
                                            .catalog = tools.nodes.catalog.Catalog(),
                                            .applied = &tools.nodes.applied,
                                            .edited = FixedId(SecondFunctionId)},
                tools.nodes.catalog.Registry()) {
        Allocator& allocator = tools.nodes.env.allocator;
        auto made = SharedPtr<editor::test::GraphViewTestShaper>::TryMake(allocator, allocator);
        if (made) {
            shaper = SharedPtr<ui::TextShaper>(made.Value());
        }
    }

    ~DropBench() {
        target.Stop();
        tools.nodes.assets->SetCallGuard(nullptr);
    }

    bool Open() noexcept {
        return Open(nullptr);
    }

    // 모델을 열고 대상을 시작한다. usesGuard면 MF_Second를 고치는 창이다.
    bool Open(MaterialCallGuard* usedGuard) noexcept {
        if (!tools.ok || !shaper || !tools.Open()) {
            return false;
        }

        tools.nodes.assets->SetCallGuard(usedGuard);
        MaterialAssetDropArgs args;
        args.model = SharedPtr<GraphViewModel>(tools.model);
        args.assets = tools.nodes.assets.Get();
        args.index = &tools.nodes.project.index;
        args.guard = usedGuard;
        args.placed = Delegate<void(Span<const Guid>, uint32)>::CreateLambda(
            [this](Span<const Guid> nodes, uint32) noexcept {
                placed.Clear();
                CHECK(placed.TryAppend(nodes));
            });
        args.rejected = Delegate<void(ErrorCode)>::CreateLambda([this](ErrorCode error) noexcept {
            ++rejections;
            lastError = error;
        });
        return target.Start(Move(args)).IsOk();
    }

    ui::DragEvent Drag(Span<const uint64> assets) noexcept {
        Allocator& allocator = tools.nodes.env.allocator;
        Array<AssetDragItem> items(allocator);
        for (const uint64 asset : assets) {
            CHECK(items.TryPushBack(
                AssetDragItem{.path = "/Game/Nodes/Dragged", .asset = FixedId(asset)}));
        }

        auto made = SharedPtr<AssetDragOperation>::TryMake(allocator, allocator,
                                                           SharedPtr<ui::TextShaper>(shaper));
        if (made && made.Value()->Initialize(items.View(), Text(Invariant("Dragged")))) {
            drag = made.Value();
        }

        ui::DragEvent event;
        event.operation = drag;
        return event;
    }

    static GraphDropSpot Empty() noexcept {
        return {.graph = NodeAssetsGraph, .point = DropPoint};
    }

    static GraphDropSpot On(Guid node) noexcept {
        return {.graph = NodeAssetsGraph, .point = DropPoint, .node = node};
    }

    bool Drops(const GraphDropSpot& spot, Span<const uint64> assets) noexcept {
        const ui::DragEvent event = Drag(assets);
        return target.Judge(spot, event) == ui::DragOverReply::Accept &&
               drag->Verdict() == ui::DragOverReply::Accept && target.Drop(spot, event);
    }

    // reason으로 받지 않고, 놓아도 문서가 그대로인지다.
    bool Rejects(const GraphDropSpot& spot, Span<const uint64> assets, StringView reason) noexcept {
        const usize before = tools.Count();
        const ui::DragEvent event = Drag(assets);
        return target.Judge(spot, event) == ui::DragOverReply::Reject &&
               drag->ShownText().SourcePattern() == reason && !target.Drop(spot, event) &&
               tools.Count() == before;
    }

    // 놓은 index번째 노드의 종류가 type이고 자리가 놓은 점에서 offset만큼 비켜 있는지다.
    bool PlacedAs(usize index, StringView type, float offset) noexcept {
        if (index >= placed.Size()) {
            return false;
        }

        const GraphNode* node = tools.Find(placed[index]);
        for (const NodeLayout& place : tools.layout.graphs[0].nodes) {
            if (place.node == placed[index]) {
                return node != nullptr && node->type == tools.nodes.Intern(type) &&
                       place.position == DropPoint + Vec2{offset, offset};
            }
        }

        return false;
    }

    // 텍스처 노드가 가리키는 텍스처와 샘플러다.
    NodeAssetsBench::Seen Sampled(Guid id) noexcept {
        return tools.nodes.Look(SampleType, TextureField, tools.Stored(id));
    }

    AssetId Texture(Guid id) noexcept {
        return Sampled(id).asset;
    }

    // 호출 노드가 부르는 함수다.
    AssetId Function(Guid id) noexcept {
        return tools.nodes.Look(DropCallType, "materialFunction", tools.Stored(id)).asset;
    }

    GraphToolsBench tools;
    SharedPtr<ui::TextShaper> shaper;
    SharedPtr<AssetDragOperation> drag;
    Array<Guid> placed;
    usize rejections = 0;
    ErrorCode lastError = ErrorCode::None;
    MaterialAssetDropTarget target;
    MaterialCallGuard guard;
};

constexpr StringView DropTypeReason = "Only textures, material functions and parameter "
                                      "collections can be placed in a material graph";
constexpr StringView DropCircularReason = "This would cause a circular dependency";
constexpr StringView DropNodeReason = "This asset cannot be placed on this node";

} // namespace

// 에셋마다 그것을 넣은 노드가 조금씩 비켜 생기고, 한 번에 되돌려진다.
TEST(MaterialAssetDropTarget_MakesNodesForAssets) {
    DropBench bench;
    REQUIRE(bench.Open());
    const uint64 assets[] = {NormalTextureId, FirstFunctionId, CubeTextureId};
    REQUIRE(bench.Drops(DropBench::Empty(), assets));
    REQUIRE(bench.placed.Size() == 3 && bench.tools.Count() == 3);
    CHECK(bench.PlacedAs(0, SampleType, 0.0f));
    CHECK(bench.PlacedAs(1, DropCallType, 32.0f));
    CHECK(bench.PlacedAs(2, SampleType, 64.0f));
    CHECK(bench.Texture(bench.placed[0]) == FixedId(NormalTextureId));
    CHECK(bench.Function(bench.placed[1]) == FixedId(FirstFunctionId));
    CHECK(bench.Texture(bench.placed[2]) == FixedId(CubeTextureId));
    CHECK(bench.tools.nodes.PinCount(bench.tools.Stored(bench.placed[1]), true) == 2);
    CHECK(bench.rejections == 0);
    CHECK(bench.tools.model->Undo().IsSuccess() && bench.tools.Count() == 0);
}

// 넣을 수 없는 에셋은 건너뛴다. 하나도 없으면 받지 않는다.
TEST(MaterialAssetDropTarget_SkipsOtherAssets) {
    DropBench bench;
    REQUIRE(bench.Open());
    const uint64 absent[] = {AbsentAssetId};
    CHECK(bench.Rejects(DropBench::Empty(), absent, DropTypeReason));
    CHECK(bench.rejections == 0);

    // 핀을 읽을 수 없는 함수는 놓을 때 드러난다. 나머지는 빈 자리 없이 놓인다.
    const uint64 mixed[] = {AbsentAssetId, ClashFunctionId, MaskTextureId};
    REQUIRE(bench.Drops(DropBench::Empty(), mixed));
    CHECK(bench.placed.Size() == 1 && bench.PlacedAs(0, SampleType, 0.0f));
    CHECK(bench.rejections == 1 && bench.lastError != ErrorCode::None);

    // 모두 실패하면 문서는 그대로고 한 번 알린다.
    const uint64 broken[] = {ClashFunctionId};
    const usize before = bench.tools.Count();
    CHECK(!bench.Drops(DropBench::Empty(), broken));
    CHECK(bench.tools.Count() == before && bench.rejections == 2);
}

// 텍스처 노드에 놓으면 첫 텍스처로 바뀌고 샘플러도 맞는다.
TEST(MaterialAssetDropTarget_ReplacesTexture) {
    DropBench bench;
    REQUIRE(bench.tools.ok);
    constexpr Guid Sample = ToolNode(1);
    constexpr Guid Sum = ToolNode(2);
    constexpr Guid Plane = ToolNode(3);
    REQUIRE(bench.tools.AddMismatched(Sample, MaskTextureId));
    REQUIRE(bench.tools.Add(0, Sum, SumType));
    REQUIRE(bench.tools.Add(0, Plane, "Material.TextureSampleParameter2D"));
    REQUIRE(bench.Open());

    const uint64 textures[] = {NormalTextureId, MaskTextureId};
    REQUIRE(bench.Drops(DropBench::On(Sample), textures));
    CHECK(bench.tools.Count() == 3 && bench.placed.IsEmpty());
    CHECK(bench.Texture(Sample) == FixedId(NormalTextureId));
    CHECK(bench.Sampled(Sample).sampler == static_cast<int64>(SamplerType::Normal));
    CHECK(bench.tools.model->Undo().IsSuccess());
    CHECK(bench.Texture(Sample) == FixedId(MaskTextureId));

    // 핀 위도 그 노드다.
    const uint64 normal[] = {NormalTextureId};
    GraphDropSpot pin = DropBench::Empty();
    pin.pin = editor::GraphPinRef{};
    pin.pin->node = Sample;
    CHECK(bench.Drops(pin, normal));
    CHECK(bench.Texture(Sample) == FixedId(NormalTextureId));

    // 텍스처를 담지 않는 노드, 함수, 모양이 다른 텍스처, 없는 노드는 받지 않는다.
    const uint64 function[] = {FirstFunctionId};
    const uint64 cube[] = {CubeTextureId};
    CHECK(bench.Rejects(DropBench::On(Sum), normal, DropNodeReason));
    CHECK(bench.Rejects(DropBench::On(Sample), function, DropNodeReason));
    CHECK(bench.Rejects(DropBench::On(Plane), cube, DropNodeReason));
    CHECK(bench.Rejects(DropBench::On(ToolNode(99)), normal, DropNodeReason));
    CHECK(bench.rejections == 0);
}

// 고치는 함수를 다시 부르게 될 함수는 받지 않는다. 다른 것과 함께면 그것만 빠진다.
TEST(MaterialAssetDropTarget_RefusesCircularCalls) {
    DropBench bench;
    REQUIRE(bench.tools.ok);
    REQUIRE(bench.Open(&bench.guard));
    const uint64 circular[] = {SecondFunctionId, FunctionInstanceId};
    CHECK(bench.Rejects(DropBench::Empty(), circular, DropCircularReason));
    CHECK(bench.rejections == 0 && !bench.guard.TakeRefusal());

    const uint64 mixed[] = {SecondFunctionId, FirstFunctionId};
    REQUIRE(bench.Drops(DropBench::Empty(), mixed));
    CHECK(bench.placed.Size() == 1 && bench.PlacedAs(0, DropCallType, 0.0f));
    CHECK(bench.Function(bench.placed[0]) == FixedId(FirstFunctionId));
    CHECK(bench.rejections == 1 && bench.lastError == ErrorCode::DependencyFailed);
    CHECK(bench.guard.TakeRefusal());
}

// 시작하기 전과 멈춘 뒤, 에셋이 아닌 끌기에는 답하지 않는다.
TEST(MaterialAssetDropTarget_IgnoresOtherDrags) {
    DropBench bench;
    REQUIRE(bench.tools.ok && bench.shaper);
    const uint64 normal[] = {NormalTextureId};
    const ui::DragEvent event = bench.Drag(normal);
    CHECK(bench.target.Judge(DropBench::Empty(), event) == ui::DragOverReply::Unhandled);
    CHECK(bench.target.Start({}).Error() == ErrorCode::InvalidArgument);
    REQUIRE(bench.Open());
    CHECK(bench.target.Judge(DropBench::Empty(), {}) == ui::DragOverReply::Unhandled);
    CHECK(!bench.target.Drop(DropBench::Empty(), {}));
    CHECK(bench.target.Judge(DropBench::Empty(), event) == ui::DragOverReply::Accept);
    bench.target.Leave(event);
    CHECK(bench.drag->Verdict() == ui::DragOverReply::Unhandled);
    bench.target.Stop();
    CHECK(!bench.target.Drop(DropBench::Empty(), event) && bench.tools.Count() == 0);
}

} // namespace material_asset_drop_target_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
