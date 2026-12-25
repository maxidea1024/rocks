#include "../Private/SoundValueRecord.h"
#include "SoundGraphMemberTestScene.h"

#include <Base/InitializerList.h>
#include <NodeGraph/GraphPinValue.h>
#include <SoundGraphTools/SoundGraphAssetDrop.h>
#include <SoundGraphTools/SoundGraphEditTools.h>
#include <SoundGraphTools/SoundGraphPatchTools.h>
#include <SoundGraphTools/SoundGraphPromote.h>

// 사운드 에셋 놓기 시험이다(Docs/Design/AudioSystem 3.60a.8절): 모든 노드 종류의 핀 판정, 핀 값과
// 새 입력, 노드와 함께 놓기, 입력만 놓기, Patch 노드, 되돌리기.
namespace sound_graph_asset_drop_tests_file {

using namespace sound_graph_member_test_scene;
using nodegraph::PinDirection;

namespace {

constexpr Guid DropAssets[] = {{0x534e444452504131ull, 1}, {0x534e444452504132ull, 2}};
constexpr Guid DropPatch{0x534e444452505054ull, 1};
constexpr Guid OtherPatch{0x534e444452505054ull, 2};
constexpr float PatchLevel = 0.75f;
constexpr SoundPinType AssetTypes[] = {SoundPinType::Clip, SoundPinType::WaveTableBank};

SoundGraphDroppedAssets Dropped(SoundPinType type, usize count = 1) noexcept {
    return {type, Span<const Guid>(DropAssets, count)};
}

template <class Struct>
Guid AssetOf(SoundPinType type, const Struct& value) noexcept {
    return type == SoundPinType::Clip ? value.clipAsset.value : value.waveTableBankAsset.value;
}

struct DropScene : MemberScene {
    using MemberScene::MemberScene;

    SoundGraphPinDrop Judge(const SoundGraphPinRef& pin,
                            const SoundGraphDroppedAssets& dropped) noexcept {
        SoundGraphPinDrop drop = SoundGraphPinDrop::NotInput;
        CHECK(Run(
            [&](const SoundGraphMemberEditContext& context, nodegraph::GraphCommandList&) noexcept {
                auto judged = JudgeSoundGraphPinDrop(context, pin, dropped);
                drop = judged ? judged.Value() : drop;
                return judged.IsOk();
            }));
        return drop;
    }

    bool OnPin(const SoundGraphPinRef& pin, const SoundGraphDroppedAssets& dropped,
               Guid& input) noexcept {
        return Run([&](const SoundGraphMemberEditContext& context,
                       nodegraph::GraphCommandList& list) noexcept {
            auto made = DropSoundAssetsOnPin(context, pin, dropped, layout, ids, list);
            input = made ? made.Value() : Guid{};
            return made.IsOk();
        });
    }

    Guid Node(StringView type, const SoundGraphDroppedAssets& dropped, bool setValue) noexcept {
        Guid node{};
        const bool done = Run([&](const SoundGraphMemberEditContext& context,
                                  nodegraph::GraphCommandList& list) noexcept {
            auto made = PlaceSoundAssetNode(context, document.env.Intern(type), dropped, setValue,
                                            Spot(640.0f), ids, list);
            node = made ? made.Value() : Guid{};
            return made.IsOk();
        });
        return done ? node : Guid{};
    }

    Guid Input(const SoundGraphDroppedAssets& dropped) noexcept {
        Guid node{};
        const bool done = Run([&](const SoundGraphMemberEditContext& context,
                                  nodegraph::GraphCommandList& list) noexcept {
            auto made = PlaceSoundAssetInput(context, dropped, Spot(), ids, list);
            node = made ? made.Value() : Guid{};
            return made.IsOk();
        });
        return done ? node : Guid{};
    }

    bool Patches(Span<const Guid> patches, const SoundGraphPatchProvider& provider,
                 Array<Guid>& created) noexcept {
        return Run([&](const SoundGraphMemberEditContext& context,
                       nodegraph::GraphCommandList& list) noexcept {
            return PlaceSoundGraphPatches(context, patches, provider, document.env.names, Spot(),
                                          ids, list, created)
                .IsOk();
        });
    }

    // pin에 이어진 노드다(없으면 0).
    Guid Source(const SoundGraphPinRef& pin) noexcept {
        for (const nodegraph::GraphEdge& edge : document.Graph(pin.graph).edges) {
            if (edge.toNode == pin.node && edge.toPin == pin.pin) {
                return edge.fromNode;
            }
        }

        return Guid{};
    }

    // node 핀의 저장 에셋이다(없으면 0).
    Guid Stored(const SoundGraphPinRef& pin, SoundPinType type) noexcept {
        SoundPinValue value(document.env.objects.ObjectAllocator());
        const nodegraph::PinValueEntry* entry =
            nodegraph::FindInputDefault(*document.Find(pin.node), pin.pin);
        return entry != nullptr && Load(entry->value.bytes.View(), value) ? AssetOf(type, value)
                                                                          : Guid{};
    }

    // node가 dropped를 기본값으로 갖는 입력인지다. array면 배열 입력이다.
    bool HoldsDropped(Guid node, const SoundGraphDroppedAssets& dropped, bool array) noexcept {
        const nodegraph::GraphNode* found = document.Find(node);
        const SoundDocumentNodeType* type =
            found != nullptr ? document.env.catalog.Find(found->type) : nullptr;
        SoundGraphInputProperties held(document.env.objects.ObjectAllocator());
        if (type == nullptr || type->role != SoundDocumentRole::Input ||
            type->valueType != (array ? SoundArrayTypeOf(dropped.type) : dropped.type) ||
            !Load(found->properties.bytes.View(), held)) {
            return false;
        }

        if (!array) {
            return AssetOf(dropped.type, held) == dropped.assets[0] && held.arrayValue.IsEmpty();
        }

        bool same = held.arrayValue.Size() == dropped.assets.Size() &&
                    AssetOf(dropped.type, held) == Guid{};
        for (usize at = 0; same && at < held.arrayValue.Size(); ++at) {
            same = AssetOf(dropped.type, held.arrayValue[at]) == dropped.assets[at];
        }

        return same;
    }

    Vec2 PositionOf(Guid node) noexcept {
        for (const nodegraph::NodeLayout& at : layout.graphs[0].nodes) {
            if (at.node == node) {
                return at.position;
            }
        }

        return Vec2{};
    }

    template <class Struct>
    bool Load(Span<const uint8> record, Struct& out) noexcept {
        SoundToolsEnv& env = document.env;
        return LoadSoundRecord(env.objects, env.objects.OwnerAccess(), env.allocator, record, out)
            .IsOk();
    }
};

SoundGraphPinRef PinOf(SoundToolsEnv& env, Guid node, StringView pin,
                       PinDirection direction = PinDirection::Input) noexcept {
    return {SoundMainGraphId, node, env.Intern(pin), direction};
}

} // namespace

// 노드 종류마다 핀마다 판정이 표와 같다. 받는 핀이면 놓이고 되돌아온다. 받지 않으면 명령이 없다.
TEST(SoundGraphAssetDrop_EveryPin) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    uint32 values = 0;
    uint32 inputs = 0;
    for (const SoundDocumentNodeType& type : SoundDocumentNodeTypes()) {
        SoundDocument document(env);
        const Guid node = AddReadyNode(document, type);
        DropScene scene(document);
        REQUIRE(scene.ready);
        const nodegraph::GraphReadView view = scene.mutator.View();
        nodegraph::PinList pins(env.allocator);
        // 고르지 않은 Patch 노드는 핀이 없다.
        REQUIRE(view.CollectPins(*view.FindGraph(SoundMainGraphId), *document.Find(node), pins));
        CHECK(!pins.View().IsEmpty() || type.role == SoundDocumentRole::Patch);
        for (const nodegraph::PinDescriptor& pin : pins.View()) {
            const SoundGraphPinRef at{SoundMainGraphId, node, pin.key, pin.direction};
            const auto held = static_cast<SoundPinType>(pin.type);
            for (const SoundPinType dropped : AssetTypes) {
                for (const usize count : {usize{1}, usize{2}}) {
                    const bool array = held == SoundArrayTypeOf(dropped);
                    const SoundGraphPinDrop expected =
                        pin.direction == PinDirection::Output ? SoundGraphPinDrop::NotInput
                        : array                               ? SoundGraphPinDrop::ConnectInput
                        : held != dropped                     ? SoundGraphPinDrop::WrongType
                        : count > 1                           ? SoundGraphPinDrop::OneOnly
                                                              : SoundGraphPinDrop::SetValue;
                    const SoundGraphDroppedAssets assets = Dropped(dropped, count);
                    CHECK(scene.Judge(at, assets) == expected);
                    Guid input{};
                    CHECK(scene.OnPin(at, assets, input) == TakesSoundGraphPinDrop(expected));
                    if (expected == SoundGraphPinDrop::SetValue) {
                        ++values;
                        CHECK(input == Guid{} && scene.Stored(at, dropped) == assets.assets[0]);
                        REQUIRE(scene.Undo());
                    } else if (expected == SoundGraphPinDrop::ConnectInput) {
                        ++inputs;
                        CHECK(scene.HoldsDropped(input, assets, true));
                        CHECK(scene.Source(at) == input);
                        REQUIRE(scene.Undo());
                    }

                    CHECK(document.Graph(SoundMainGraphId).nodes.Size() == 1);
                    CHECK(document.Find(node)->inputDefaults.IsEmpty());
                }
            }
        }
    }

    CHECK(values > 0 && inputs > 0);
}

// 이어진 핀은 하나를 받지 않는다. 배열 핀에 여럿을 놓으면 새 입력으로 바뀌고 이름은 핀 이름이다.
TEST(SoundGraphAssetDrop_ConnectedPin) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundDocument document(env);
    const Guid clip = document.AddInput("Sound.Input.Clip", "Clip", 0.0f);
    const Guid clips = document.AddInput("Sound.Input.ClipArray", "Array", 0.0f);
    const Guid player = document.Add("Sound.ClipPlayer.Mono");
    const Guid get = document.Add("Sound.ArrayGet.Clip");
    document.Connect(clip, "Value", player, "Clip");
    document.Connect(clips, "Value", get, "Array");
    DropScene scene(document);
    REQUIRE(scene.ready);
    const SoundGraphPinRef single = PinOf(env, player, "Clip");
    const SoundGraphPinRef array = PinOf(env, get, "Array");
    CHECK(scene.Judge(single, Dropped(SoundPinType::Clip)) == SoundGraphPinDrop::Connected);
    CHECK(scene.Judge(array, Dropped(SoundPinType::Clip)) == SoundGraphPinDrop::Connected);
    Guid input{};
    CHECK(!scene.OnPin(single, Dropped(SoundPinType::Clip), input));

    const usize edges = document.Graph(SoundMainGraphId).edges.Size();
    REQUIRE(scene.OnPin(array, Dropped(SoundPinType::Clip, 2), input));
    CHECK(document.Graph(SoundMainGraphId).edges.Size() == edges);
    CHECK(scene.Source(array) == input);
    CHECK(scene.HoldsDropped(input, Dropped(SoundPinType::Clip, 2), true));
    CHECK(scene.Find(SoundGraphMemberKind::Input, "Array_1") != nullptr);
    REQUIRE(scene.Undo());
    CHECK(scene.Source(array) == clips);
    CHECK(scene.Judge(PinOf(env, player, "Missing"), Dropped(SoundPinType::Clip)) ==
          SoundGraphPinDrop::NotInput);
}

// 메뉴에 남는 모든 종류를 놓을 수 있고, 새 입력이나 핀 값이 그 종류의 첫 맞는 핀에 간다. 남지 않는
// 종류는 InvalidArgument다.
TEST(SoundGraphAssetDrop_PlacesNodes) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    uint32 taken = 0;
    for (const SoundDocumentNodeType& type : SoundDocumentNodeTypes()) {
        for (const SoundPinType dropped : AssetTypes) {
            for (const usize count : {usize{1}, usize{2}}) {
                SoundDocument document(env);
                DropScene scene(document);
                REQUIRE(scene.ready);
                const SoundGraphDroppedAssets assets = Dropped(dropped, count);
                const bool takes = TakesSoundGraphAssets(env.registry, env.catalog.Domain(),
                                                         env.Intern(type.type), assets);
                const Guid node = scene.Node(type.type, assets, false);
                CHECK((node != Guid{}) == takes);
                if (!takes) {
                    CHECK(document.Graph(SoundMainGraphId).nodes.IsEmpty());
                    continue;
                }

                ++taken;
                const nodegraph::Graph& graph = document.Graph(SoundMainGraphId);
                REQUIRE(graph.nodes.Size() == 2 && graph.edges.Size() == 1);
                CHECK(graph.edges[0].toNode == node);
                CHECK(scene.HoldsDropped(graph.edges[0].fromNode, assets, count > 1));
                CHECK(scene.PositionOf(graph.edges[0].fromNode).x < scene.PositionOf(node).x);
                CHECK(document.Find(node)->inputDefaults.IsEmpty());
                const Name pin = graph.edges[0].toPin;
                REQUIRE(scene.Undo());
                CHECK(document.Graph(SoundMainGraphId).nodes.IsEmpty());

                const Guid valued = scene.Node(type.type, assets, true);
                CHECK((valued != Guid{}) == (count == 1));
                if (count == 1) {
                    REQUIRE(document.Graph(SoundMainGraphId).nodes.Size() == 1);
                    CHECK(scene.Stored({SoundMainGraphId, valued, pin, PinDirection::Input},
                                       dropped) == assets.assets[0]);
                }
            }
        }
    }

    CHECK(taken > 0);
    CHECK(!TakesSoundGraphAssets(env.registry, env.catalog.Domain(), env.Intern("Sound.Nothing"),
                                 Dropped(SoundPinType::Clip)));
}

// 입력만 만든다. 이름은 Input이고 겹치면 새로 짓는다.
TEST(SoundGraphAssetDrop_PlacesInput) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundDocument document(env);
    DropScene scene(document);
    REQUIRE(scene.ready);
    for (const SoundPinType dropped : AssetTypes) {
        for (const usize count : {usize{1}, usize{2}}) {
            const Guid node = scene.Input(Dropped(dropped, count));
            CHECK(scene.HoldsDropped(node, Dropped(dropped, count), count > 1));
        }
    }

    CHECK(scene.members.members.Size() == 4);
    CHECK(scene.Find(SoundGraphMemberKind::Input, "Input") != nullptr);
    CHECK(scene.Find(SoundGraphMemberKind::Input, "Input_3") != nullptr);
    CHECK(scene.Input(Dropped(SoundPinType::Float)) == Guid{});
}

// Patch 노드는 핀 사본과 기본값을 갖고 아래로 차례로 놓인다. 그대로 갱신해도 바뀌지 않는다. 없는
// Patch는 NotFound이고, interface에 문제가 있는 Patch는 핀 없이 놓인다.
TEST(SoundGraphAssetDrop_PlacesPatches) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundDocument level(env);
    (void)level.AddInput("Sound.Input.Float", "Level", PatchLevel);
    (void)level.Add("Sound.ValueOutput.Float", NamedOutput(env, "Result"));
    SoundDocument broken(env);
    (void)broken.AddInput("Sound.Input.Float", "", 0.0f);
    REQUIRE(level.ready && broken.ready);
    SoundGraphPatchSources patches(env.allocator);
    REQUIRE(patches.Add(DropPatch, "Level", level.document));
    REQUIRE(patches.Add(OtherPatch, "Broken", broken.document));

    SoundDocument document(env);
    DropScene scene(document);
    REQUIRE(scene.ready);
    Array<Guid> created(env.allocator);
    const Guid both[] = {DropPatch, OtherPatch};
    REQUIRE(scene.Patches(both, patches, created));
    REQUIRE(created.Size() == 2);
    CHECK(scene.PositionOf(created[1]).y > scene.PositionOf(created[0]).y);
    const nodegraph::GraphReadView view = scene.mutator.View();
    const nodegraph::Graph* graph = view.FindGraph(SoundMainGraphId);
    nodegraph::PinList pins(env.allocator);
    REQUIRE(view.CollectPins(*graph, *document.Find(created[0]), pins));
    REQUIRE(pins.Size() == 2);
    CHECK(pins.View()[0].key == env.Intern("Level"));
    CHECK(pins.View()[1].key == env.Intern("Result"));
    pins.Clear();
    REQUIRE(view.CollectPins(*graph, *document.Find(created[1]), pins));
    CHECK(pins.Size() == 0);

    SoundPatchRefreshResult counts;
    REQUIRE(scene.Run([&](const SoundGraphMemberEditContext& context,
                          nodegraph::GraphCommandList& list) noexcept {
        return RefreshSoundGraphPatchNodes(context.view, patches, env.catalog, env.names,
                                           env.objects, context.access, env.allocator, list, counts)
            .IsOk();
    }));
    CHECK(counts.unchanged == 1 && counts.skipped == 1 && counts.updated == 0);

    const Guid missing[] = {DropAssets[0]};
    CHECK(!scene.Patches(missing, patches, created));
    CHECK(created.Size() == 2 && document.Graph(SoundMainGraphId).nodes.Size() == 2);
}

} // namespace sound_graph_asset_drop_tests_file
