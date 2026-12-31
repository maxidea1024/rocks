#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Graph/AnimationGraphAssetMatch.h"
#include "../Private/Graph/Assets/AnimationGraphAssetDropTarget.h"
#include "AnimationGraphMachineTestBench.h"

#include <Animation/AnimationClip.generated.h>
#include <Animation/AnimationClip.h>
#include <Animation/Blend/AnimationBlend.generated.h>
#include <Animation/Blend/AnimationBlend.h>
#include <Animation/Composition/AnimationComposition.generated.h>
#include <Animation/Composition/AnimationComposition.h>
#include <AnimationGraph/AnimationNodeRegistry.h>
#include <AnimationGraph/AnimationValueType.h>
#include <AnimationGraph/Nodes/AnimationCallParameter.generated.h>
#include <AnimationGraph/Nodes/AnimationCallParameter.h>
#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Optional.h>
#include <EditorFramework/DragDrop/AssetDragOperation.h>
#include <NodeGraph/NodePropertyReader.h>
#include <NodeGraph/NodePropertyWriter.h>
#include <Object/NativeClass.h>

// 그래프 창에 Asset Browser의 에셋을 끌어 놓는 시험이다(Docs/Design/AnimationGraph 27.2, 27.7절).
namespace rocks::editor::animation_graph_asset_drop_tests {

using namespace animation_graph_editor_test_support;

constexpr uint64 HorseWalkId = ExtraId + 0x40;
constexpr uint64 AimClipId = ExtraId + 0x41;
constexpr uint64 AimBlendId = ExtraId + 0x42;
constexpr uint64 AttackId = ExtraId + 0x43;
constexpr uint64 GoneId = 0x9999;

template <class T>
AssetDragItem Item(StringView path, AssetId asset) noexcept {
    return {.path = path, .asset = asset, .type = ObjectTypeIdOf<T>()};
}

AssetDragItem Run() noexcept {
    return Item<AnimationClip>("/Game/Run", FixedId(RunId));
}

AssetDragItem Walk() noexcept {
    return Item<AnimationClip>("/Game/Walk", FixedId(WalkId));
}

AssetDragItem MoveBlend() noexcept {
    return Item<AnimationBlend>("/Game/Move", FixedId(BlendId));
}

AssetDragItem Aim() noexcept {
    return Item<AnimationBlend>("/Game/Aim", FixedId(AimBlendId));
}

struct DropBench : MachineWindowBench {
    // 메시 공간 가산 클립 하나를 쓰는 블렌드다.
    bool MakeAim() noexcept {
        return assets.MakeClip("/Game/AimUp", AimClipId, SkeletonId,
                               [](AnimationClip& clip) noexcept {
                                   clip.additive.type = AdditiveType::MeshSpaceRotation;
                                   return true;
                               }) &&
               assets.Create<AnimationBlend>("/Game/Aim", AimBlendId) &&
               assets.Change<AnimationBlend>(
                   assets.Asset(AimBlendId), [&](AnimationBlend& blend) noexcept {
                       ObjectRegistry& registry = assets.Packages().Registry();
                       const ObjectAccessContext access = assets.Packages().Access();
                       const ObjectHandle self = assets.Asset(AimBlendId);
                       blend.loop = false;
                       return InitializeAnimationBlend(blend, 1) &&
                              registry.SetReference(access, self, blend.skeleton,
                                                    assets.Asset(SkeletonId)) &&
                              AddAnimationBlendClip(registry, access, self,
                                                    assets.Asset(AimClipId)) &&
                              blend.samples.TryPushBack(AnimationBlendSample());
                   });
    }

    SharedPtr<AssetDragOperation> DragAssets(Span<const AssetDragItem> items) noexcept {
        auto made = SharedPtr<AssetDragOperation>::TryMake(screen.allocator, screen.allocator,
                                                           screen.MakeShaper());
        return made && made.Value()->Initialize(items, Text::FromValue("Dragged"))
                   ? made.Value()
                   : SharedPtr<AssetDragOperation>();
    }

    ui::DragEvent AssetEvent(const SharedPtr<AssetDragOperation>& drag, Vec2 point) noexcept {
        const Vec2 panel = Canvas().View().GraphToPanel(point);
        return {.pointer = {ui::PointerEventType::Move, Canvas().GetGeometry().render.Apply(panel)},
                .modifiers = {},
                .operation = drag};
    }

    // 부르는 노드가 graph를 부르고 Float 파라미터 핀 pin 하나를 갖게 한다.
    bool SetCalledWithValue(AssetId graph, StringView pin) noexcept {
        const TypeSchema& element = GeneratedType<AnimationCallParameter>::Schema();
        nodegraph::NodePropertyWriter entry(screen.allocator, element);
        if (!entry.WriteText("name", pin) || !entry.WriteEnum("type", AnimationValueType::Float)) {
            return false;
        }

        auto record = entry.Finish();
        nodegraph::NodePropertyWriter writer(screen.allocator,
                                             GeneratedType<AnimationCallGraphProperties>::Schema());
        if (!record || !writer.WriteText("name", "Upper") ||
            !writer.WriteGuid("graph", graph.value) ||
            !writer.WriteRecordArray("parameters", element,
                                     Span<const Array<uint8>>(&record.Value(), 1))) {
            return false;
        }

        auto bytes = writer.Finish();
        return bytes && SetProperties(call, bytes.Value());
    }

    // point 위의 판정과 글이다. 나간 것처럼 끝낸다.
    bool Hovers(Span<const AssetDragItem> items, Vec2 point, ui::DragOverReply reply,
                StringView hint) noexcept {
        const auto drag = DragAssets(items);
        if (!drag) {
            return false;
        }

        const ui::DragEvent event = AssetEvent(drag, point);
        const bool isReply = Canvas().OnDragOver(event) == reply;
        const bool isHint = ShowsAs(drag->ShownText(), hint);
        Canvas().OnDragLeave(event);
        return isReply && isHint && drag->Verdict() == ui::DragOverReply::Unhandled;
    }

    template <usize Count>
    bool Accepts(const AssetDragItem (&items)[Count], Vec2 point, StringView hint) noexcept {
        return Hovers(items, point, ui::DragOverReply::Accept, hint);
    }

    // 거절하고, 놓아도 아무것도 바뀌지 않는다.
    template <usize Count>
    bool Refuses(const AssetDragItem (&items)[Count], Vec2 point, StringView hint) noexcept {
        const usize undos = UndoCount();
        return Hovers(items, point, ui::DragOverReply::Reject, hint) && !DropAssets(items, point) &&
               UndoCount() == undos;
    }

    // 창이 놓을 때와 같은 순서다: 놓기 직전의 over, 놓기, leave.
    template <usize Count>
    bool DropAssets(const AssetDragItem (&items)[Count], Vec2 point) noexcept {
        const auto drag = DragAssets(items);
        if (!drag) {
            return false;
        }

        const ui::DragEvent event = AssetEvent(drag, point);
        (void)Canvas().OnDragOver(event);
        const bool isDropped = Canvas().OnDrop(event);
        Canvas().OnDragLeave(event);
        return Settle() && isDropped;
    }

    // 노드를 화면에 두고 몸통의 점을 준다. 상자가 아닌 노드면 가운데다.
    Vec2 BodyOf(Guid node) noexcept {
        CHECK(Canvas().JumpToNode(node) && Settle());
        const GraphNodeElement* const element = Canvas().FindNodeElement(node);
        const Optional<Box2<float>> bounds = Canvas().NodeBounds(node);
        CHECK(element != nullptr && bounds);
        if (element == nullptr || !bounds) {
            return EmptySpot;
        }

        return element->Content().form == GraphNodeForm::Box ? bounds->min + NodeGrabInset
                                                             : bounds->Center();
    }

    Vec2 PinOf(Guid node, StringView pin) noexcept {
        CHECK(Canvas().JumpToNode(node) && Settle());
        auto name = assets.env.names.TryIntern(pin);
        const Optional<Vec2> end =
            name ? Canvas().PinEndpoint({node, name.Value(), nodegraph::PinDirection::Input})
                 : Optional<Vec2>();
        CHECK(end);
        return end ? Canvas().View().PanelToGraph(*end) : EmptySpot;
    }

    // node의 속성을 fn(NodePropertyReader&)으로 본다.
    template <class Fn>
    bool ReadNode(Guid id, Fn&& fn) noexcept {
        bool same = false;
        CHECK(ReadShown([&](const nodegraph::Graph& graph) noexcept {
            for (const nodegraph::GraphNode& node : graph.nodes) {
                const AnimationNodeType* const type =
                    node.id == id ? registration.Nodes().Documents().Catalog().Find(node.type)
                                  : nullptr;
                if (type == nullptr) {
                    continue;
                }

                auto reader = OpenAnimationNodeProperties(*type, node.properties.bytes.View(),
                                                          screen.allocator);
                same = reader && fn(reader.Value());
            }
        }));
        return same;
    }

    bool Uses(Guid node, StringView field, AssetId asset) noexcept {
        return ReadNode(node, [&](nodegraph::NodePropertyReader& reader) noexcept {
            const auto value = reader.ReadGuid(field, Guid{});
            return value && value.Value() == asset.value;
        });
    }

    bool Loops(Guid node, bool expected) noexcept {
        return ReadNode(node, [&](nodegraph::NodePropertyReader& reader) noexcept {
            // 구조체의 기본값과 같으면 적히지 않는다.
            const auto value = reader.ReadBool("loop", true);
            return value && value.Value() == expected;
        });
    }

    bool Named(Guid node, StringView expected) noexcept {
        return ReadNode(node, [&](nodegraph::NodePropertyReader& reader) noexcept {
            const auto name = reader.ReadText("name");
            return name && name.Value() == expected;
        });
    }

    // 이 그래프의 스켈레톤을 바꾼다. id가 0이면 비운다.
    bool SetSkeleton(uint64 id) noexcept {
        const auto object = OpenAssetObject(assets.Packages(), graphAsset);
        return object &&
               assets.Change<AnimationGraph>(object.Value(), [&](AnimationGraph& graph) noexcept {
                   return assets.Packages().Registry().SetReference(
                       assets.Packages().Access(), object.Value(), graph.skeleton,
                       id == 0 ? ObjectHandle{} : assets.Asset(id));
               });
    }
};

// ---- 놓기 ----

TEST(EditorAnimation_GraphAssetDropCreates) {
    DropBench bench;
    REQUIRE(bench.OpenMembers() && bench.MakeAim());
    const usize nodes = bench.NodeCount();
    const usize undos = bench.UndoCount();

    CHECK(bench.Accepts({Run()}, EmptySpot, "Create Play Clip for Run"));
    CHECK(bench.NodeCount() == nodes && bench.UndoCount() == undos);
    REQUIRE(bench.DropAssets({Run()}, EmptySpot));
    const Guid clip = bench.FindNode(AnimationClipNodeKey);
    CHECK(bench.NodeCount() == nodes + 1 && bench.UndoCount() == undos + 1);
    // 클립의 loop는 거짓이고, 노드의 기본값은 참이다.
    CHECK(bench.Uses(clip, "clip", FixedId(RunId)) && bench.Loops(clip, false));
    CHECK(bench.Canvas().IsSelected(clip) && bench.Canvas().Selection().Count() == 1);

    CHECK(bench.Accepts({MoveBlend()}, EmptySpot, "Create Play Blend for Move"));
    REQUIRE(bench.DropAssets({MoveBlend()}, EmptySpot));
    const Guid blend = bench.FindNode(AnimationBlendNodeKey);
    CHECK(bench.Uses(blend, "blend", FixedId(BlendId)) && bench.Loops(blend, true));

    CHECK(bench.Accepts({Aim()}, EmptySpot, "Create Aim Offset for Aim"));
    REQUIRE(bench.DropAssets({Aim()}, EmptySpot));
    const Guid apply = bench.FindNode(AnimationApplyAdditiveNodeKey);
    CHECK(bench.NodeCount() == nodes + 4 && bench.EdgeCount() == 1);
    CHECK(bench.Canvas().IsSelected(apply) && bench.Canvas().Selection().Count() == 2);
    CHECK(bench.UndoCount() == undos + 3);
    REQUIRE(bench.Undo());
    CHECK(bench.NodeCount() == nodes + 2 && bench.EdgeCount() == 0);
    CHECK(bench.window.notices == 0);
}

TEST(EditorAnimation_GraphAssetDropCreatesMany) {
    DropBench bench;
    REQUIRE(bench.OpenMembers() && bench.MakeAim());
    const usize nodes = bench.NodeCount();
    const usize undos = bench.UndoCount();
    CHECK(bench.Accepts({Run(), Aim(), Walk()}, EmptySpot, "Create 4 nodes"));
    REQUIRE(bench.DropAssets({Run(), Aim(), Walk()}, EmptySpot));
    CHECK(bench.NodeCount() == nodes + 4 && bench.UndoCount() == undos + 1);
    CHECK(bench.Canvas().Selection().Count() == 4);
    REQUIRE(bench.Undo());
    CHECK(bench.NodeCount() == nodes);
}

TEST(EditorAnimation_GraphAssetDropConnects) {
    DropBench bench;
    REQUIRE(bench.OpenMembers() && bench.MakeAim());
    const Guid result = bench.FindNode(AnimationOutputNodeKey);
    const Vec2 pin = bench.PinOf(result, "Result");
    CHECK(bench.Accepts({Run()}, pin, "Create Play Clip for Run and connect it"));
    CHECK(bench.Refuses({Run(), Walk()}, pin, "Only one asset can be placed here"));
    REQUIRE(bench.DropAssets({Run()}, pin));
    CHECK(bench.EdgeCount() == 1);

    // 가산 입력에는 블렌드만 잇는다.
    REQUIRE(bench.AddFromMenu("Apply Additive", {-600, 300}));
    const Guid apply = bench.FindNode(AnimationApplyAdditiveNodeKey);
    CHECK(bench.Accepts({Aim()}, bench.PinOf(apply, "Additive"),
                        "Create Play Blend for Aim and connect it"));
    CHECK(bench.Accepts({Aim()}, bench.PinOf(apply, "Base"),
                        "Create Aim Offset for Aim and connect it"));
}

TEST(EditorAnimation_GraphAssetDropChangesNodes) {
    DropBench bench;
    REQUIRE(bench.OpenMembers() && bench.MakeAim());
    REQUIRE(bench.AddFromMenu("Play Clip", NodeSpot));
    const Guid clip = bench.FindNode(AnimationClipNodeKey);
    Vec2 body = bench.BodyOf(clip);
    CHECK(bench.Accepts({Run()}, body, "Set the asset to Run"));
    REQUIRE(bench.DropAssets({Run()}, body));
    // 노드의 loop는 그대로다.
    CHECK(bench.Uses(clip, "clip", FixedId(RunId)) && bench.Loops(clip, true));
    CHECK(bench.Canvas().IsSelected(clip) && bench.Canvas().Selection().Count() == 1);
    CHECK(bench.Refuses({Run()}, body, "Already uses Run"));
    CHECK(bench.Refuses({MoveBlend()}, body, "This node does not use this type of asset"));
    CHECK(bench.Refuses({Walk(), Run()}, body, "Only one asset can be placed here"));
    CHECK(bench.Accepts({Walk()}, body, "Change Run to Walk"));
    REQUIRE(bench.DropAssets({Walk()}, body));
    CHECK(bench.Uses(clip, "clip", FixedId(WalkId)));

    // 메시 공간 가산인 것과 아닌 것은 서로 바꾸지 못한다. 빈 노드에는 넣는다.
    REQUIRE(bench.AddFromMenu("Play Blend", {-300, 400}));
    const Guid blend = bench.FindNode(AnimationBlendNodeKey);
    body = bench.BodyOf(blend);
    CHECK(bench.Accepts({Aim()}, body, "Set the asset to Aim"));
    REQUIRE(bench.DropAssets({MoveBlend()}, body));
    CHECK(bench.Refuses({Aim()}, body,
                        "Aim is a mesh space additive blend and the blend of this node is not"));
    REQUIRE(bench.Undo() && bench.DropAssets({Aim()}, body));
    CHECK(bench.Refuses({MoveBlend()}, body,
                        "The blend of this node is a mesh space additive blend and Move is not"));
}

// 부르는 노드에는 핀도 맞춘다. 끊길 선의 수를 미리 말한다.
TEST(EditorAnimation_GraphAssetDropCalls) {
    DropBench bench;
    REQUIRE(bench.OpenCaller());
    const AssetDragItem called = Item<AnimationGraph>(CalledPath, bench.called);
    CHECK(bench.Refuses({called}, bench.BodyOf(bench.call), "Already uses Called"));
    CHECK(bench.Accepts({called}, EmptySpot, "Create Call Graph for Called"));
    REQUIRE(bench.DropAssets({called}, EmptySpot));
    REQUIRE(bench.Canvas().Selection().Count() == 1);
    const Guid made = *bench.Canvas().Selection().begin();
    CHECK(bench.Uses(made, "graph", bench.called) && bench.Named(made, "Called"));
    CHECK(bench.HasInput(made, "Base"));
    REQUIRE(bench.DropAssets({called}, EmptySpot) && bench.Canvas().Selection().Count() == 1);
    CHECK(bench.Named(*bench.Canvas().Selection().begin(), "Called_1"));

    CHECK(bench.Refuses({Item<AnimationGraph>(GraphPath, bench.graphAsset)}, EmptySpot,
                        "An animation graph cannot call itself"));
}

TEST(EditorAnimation_GraphAssetDropRemovesConnections) {
    DropBench bench;
    REQUIRE(bench.OpenCaller());
    const auto plain = bench.Create("/Game/Plain", FixedId(SkeletonId));
    // Called의 Base는 입력 pose인데 노드의 Base는 Float 핀이다.
    REQUIRE(plain && bench.SetCalledWithValue(plain.Value(), "Base") && bench.Settle());
    const uint64 lean = bench.AddParameter("Lean");
    REQUIRE(
        lean != NoAnimationGraphMemberKey && bench.Drop(lean, EmptySpot) &&
        bench.Connect(bench.FindNode("Animation.Parameter.Float"), "Value", bench.call, "Base"));
    const usize edges = bench.EdgeCount();
    const AssetDragItem called = Item<AnimationGraph>(CalledPath, bench.called);
    const Vec2 body = bench.BodyOf(bench.call);
    CHECK(bench.Accepts({called}, body, "Change Plain to Called. 1 connection will be removed."));
    REQUIRE(bench.DropAssets({called}, body));
    CHECK(bench.Uses(bench.call, "graph", bench.called) && bench.EdgeCount() == edges - 1);
    REQUIRE(bench.Undo());
    CHECK(bench.Uses(bench.call, "graph", plain.Value()) && bench.EdgeCount() == edges);
}

// 새 그래프에 없는 핀의 선은 앞의 그래프로 돌아올 때를 위해 남는다. 끊긴다고 말하지 않는다.
TEST(EditorAnimation_GraphAssetDropKeepsMissingPins) {
    DropBench bench;
    REQUIRE(bench.OpenCaller());
    const auto plain = bench.Create("/Game/Plain", FixedId(SkeletonId));
    REQUIRE(plain && bench.SetCalled(bench.called, "Base") && bench.Settle() &&
            bench.AddFromMenu("Play Clip", {-900, 300}));
    REQUIRE(bench.Connect(bench.FindNode(AnimationClipNodeKey), "Pose", bench.call, "Base"));
    const usize edges = bench.EdgeCount();
    const AssetDragItem item = Item<AnimationGraph>("/Game/Plain", plain.Value());
    const Vec2 body = bench.BodyOf(bench.call);
    CHECK(bench.Accepts({item}, body, "Change Called to Plain"));
    REQUIRE(bench.DropAssets({item}, body));
    CHECK(bench.Uses(bench.call, "graph", plain.Value()) && bench.EdgeCount() == edges);
}

// 끄는 사이 끌고 있는 그래프가 이 그래프를 부르게 됐다. 저장하지 않은 편집이다.
TEST(EditorAnimation_GraphAssetDropBecomesRecursive) {
    DropBench bench;
    REQUIRE(bench.OpenCaller());
    const AssetDragItem items[] = {Item<AnimationGraph>(CalledPath, bench.called)};
    const auto drag = bench.DragAssets(items);
    REQUIRE(drag);
    const ui::DragEvent event = bench.AssetEvent(drag, EmptySpot);
    REQUIRE(bench.Canvas().OnDragOver(event) == ui::DragOverReply::Accept);

    EditorPackageSet& packages = bench.assets.Packages();
    const auto main = OpenAssetObject(packages, bench.graphAsset);
    const auto called = OpenAssetObject(packages, bench.called);
    REQUIRE(main && called);
    REQUIRE(
        bench.assets.Change<AnimationGraph>(called.Value(), [&](AnimationGraph& graph) noexcept {
            return packages.Registry()
                .AddReference(packages.Access(), called.Value(), graph.graphs, main.Value())
                .IsOk();
        }));
    const usize undos = bench.UndoCount();
    const auto notices = bench.window.notices;
    CHECK(!bench.Canvas().OnDrop(event) && bench.UndoCount() == undos);
    CHECK(bench.window.notices == notices + 1 &&
          ShowsAs(bench.window.detail, "An animation graph cannot call itself"));
    CHECK(bench.Canvas().OnDragOver(event) == ui::DragOverReply::Reject);
}

TEST(EditorAnimation_GraphAssetDropRefusesCallers) {
    DropBench bench;
    // 부르는 그래프의 id는 불린 쪽을 열면 바뀐다.
    REQUIRE(bench.OpenCaller());
    const AssetId caller = bench.graphAsset;
    REQUIRE(bench.Save() && bench.Frame());
    bench.CloseContent();
    bench.graphAsset = bench.called;
    REQUIRE(bench.Open() && bench.Attach());
    CHECK(bench.Refuses({Item<AnimationGraph>(GraphPath, caller)}, EmptySpot,
                        "An animation graph cannot call itself"));
}

// ---- 상태 기계 ----

TEST(EditorAnimation_GraphAssetDropMakesStates) {
    DropBench bench;
    REQUIRE(bench.OpenMachine());
    const usize nodes = bench.NodeCount();
    CHECK(bench.Accepts({Run()}, EmptySpot, "Create state Run"));
    CHECK(bench.Accepts({Run(), Walk()}, EmptySpot, "Create 2 states"));
    REQUIRE(bench.DropAssets({Run()}, EmptySpot));
    CHECK(bench.NodeCount() == nodes + 1 && bench.Canvas().Selection().Count() == 1);
    const Guid run = bench.FindNode(AnimationStateNodeKey);
    CHECK(bench.Named(run, "Run") && bench.Canvas().IsSelected(run));

    // 만든 상태에 놓으면 안의 클립을 바꾼다. 고르는 것은 상태다.
    const Vec2 body = bench.BodyOf(run);
    CHECK(bench.Refuses({Run()}, body, "Already uses Run"));
    CHECK(bench.Refuses({MoveBlend()}, body,
                        "The output of this state is connected to a node that does not use this "
                        "type of asset"));
    CHECK(bench.Accepts({Walk()}, body, "Change Run to Walk"));
    REQUIRE(bench.DropAssets({Walk()}, body));
    CHECK(bench.Named(run, "Run") && bench.Canvas().IsSelected(run));
    CHECK(bench.Refuses({Walk()}, body, "Already uses Walk"));

    // 메뉴로 만든 빈 상태다.
    const Guid empty = bench.AddState("Empty", {300, 300});
    REQUIRE(!(empty == Guid{}));
    const Vec2 inside = bench.BodyOf(empty);
    CHECK(bench.Accepts({Run()}, inside, "Create Play Clip for Run and connect it"));
    REQUIRE(bench.DropAssets({Run()}, inside));
    CHECK(bench.Refuses({Run()}, inside, "Already uses Run"));
}

// ---- 거절 ----

TEST(EditorAnimation_GraphAssetDropRefusals) {
    DropBench bench;
    REQUIRE(bench.OpenMembers() &&
            bench.assets.MakeClip("/Game/HorseWalk", HorseWalkId, OtherSkeletonId) &&
            bench.assets.Create<AnimationComposition>("/Game/Attack", AttackId));
    CHECK(bench.Refuses({Item<AnimationClip>("/Game/HorseWalk", FixedId(HorseWalkId))}, EmptySpot,
                        "HorseWalk uses a different skeleton"));
    CHECK(bench.Refuses({Run(), Item<AnimationClip>("/Game/HorseWalk", FixedId(HorseWalkId))},
                        EmptySpot, "HorseWalk uses a different skeleton"));
    CHECK(bench.Refuses({Item<AnimationClip>("/Game/Gone", FixedId(GoneId))}, EmptySpot,
                        "Gone no longer exists"));
    CHECK(bench.Refuses({Item<AnimationGraph>("/Game/Gone", FixedId(GoneId))}, EmptySpot,
                        "Gone could not be read"));
    CHECK(bench.Refuses(
        {Item<AnimationComposition>("/Game/Attack", FixedId(AttackId))}, EmptySpot,
        "Game code plays animation compositions on a slot. They cannot be placed in a graph."));
    CHECK(bench.Refuses(
        {Run(), Item<Skeleton>("/Game/Hero", FixedId(SkeletonId))}, EmptySpot,
        "Only animation clips, animation blends and animation graphs can be placed here"));
    CHECK(bench.Refuses({AssetDragItem{.path = "/Game/Moves"}}, EmptySpot,
                        "Folders cannot be placed in an animation graph"));
    CHECK(bench.window.notices == 0);

    // 스켈레톤이 없는 그래프는 스켈레톤을 보지 않는다.
    REQUIRE(bench.SetSkeleton(0));
    CHECK(bench.Accepts({Item<AnimationClip>("/Game/HorseWalk", FixedId(HorseWalkId))}, EmptySpot,
                        "Create Play Clip for HorseWalk"));
}

// 끄는 사이 바뀐 것은 놓는 순간에 다시 본다.
TEST(EditorAnimation_GraphAssetDropJudgesAgain) {
    DropBench bench;
    REQUIRE(bench.OpenMembers());
    const AssetDragItem items[] = {Run()};
    const auto drag = bench.DragAssets(items);
    REQUIRE(drag);
    const ui::DragEvent event = bench.AssetEvent(drag, EmptySpot);
    REQUIRE(bench.Canvas().OnDragOver(event) == ui::DragOverReply::Accept);
    REQUIRE(bench.SetSkeleton(OtherSkeletonId));
    const usize undos = bench.UndoCount();
    CHECK(!bench.Canvas().OnDrop(event) && bench.UndoCount() == undos);
    CHECK(bench.window.notices == 1 &&
          ShowsAs(bench.window.notice, "The assets could not be placed") &&
          ShowsAs(bench.window.detail, "Run uses a different skeleton"));
    // 끌기는 그대로인데 판정도 새로 본다.
    CHECK(bench.Canvas().OnDragOver(event) == ui::DragOverReply::Reject);
    REQUIRE(bench.SetSkeleton(SkeletonId));
    CHECK(bench.Canvas().OnDragOver(event) == ui::DragOverReply::Accept);

    // 나간 뒤의 놓기는 판정이 없다.
    REQUIRE(bench.AddFromMenu("Play Clip", NodeSpot));
    const Vec2 body = bench.BodyOf(bench.FindNode(AnimationClipNodeKey));
    const ui::DragEvent over = bench.AssetEvent(drag, body);
    REQUIRE(bench.Canvas().OnDragOver(over) == ui::DragOverReply::Accept);
    CHECK(ShowsAs(drag->ShownText(), "Set the asset to Run"));
    bench.Canvas().OnDragLeave(over);
    CHECK(!bench.Canvas().OnDrop(over));
}

// 끄는 사이 아래의 노드가 사라지면 빈 곳이다.
TEST(EditorAnimation_GraphAssetDropOnARemovedNode) {
    DropBench bench;
    REQUIRE(bench.OpenMembers() && bench.AddFromMenu("Play Clip", NodeSpot));
    const Guid clip = bench.FindNode(AnimationClipNodeKey);
    const Vec2 body = bench.BodyOf(clip);
    const AssetDragItem items[] = {Run()};
    const auto drag = bench.DragAssets(items);
    REQUIRE(drag);
    const ui::DragEvent event = bench.AssetEvent(drag, body);
    REQUIRE(bench.Canvas().OnDragOver(event) == ui::DragOverReply::Accept);
    CHECK(ShowsAs(drag->ShownText(), "Set the asset to Run"));

    nodegraph::GraphCommandList list(bench.screen.allocator);
    REQUIRE(list.RemoveNodes(bench.Canvas().Graph(), Span<const Guid>(&clip, 1)) &&
            bench.Execute(list) && bench.Settle());
    const usize nodes = bench.NodeCount();
    REQUIRE(bench.Canvas().OnDragOver(event) == ui::DragOverReply::Accept);
    CHECK(ShowsAs(drag->ShownText(), "Create Play Clip for Run"));
    CHECK(bench.Canvas().OnDrop(event) && bench.Settle() && bench.NodeCount() == nodes + 1);
    CHECK(bench.window.notices == 0);
}

// 클립은 놓을 때 처음 연다. 읽을 수 없으면 까닭을 알리고 아무것도 만들지 않는다.
TEST(EditorAnimation_GraphAssetDropUnreadableClip) {
    DropBench bench;
    REQUIRE(bench.OpenMembers());
    // 클립이라고 하지만 블렌드다.
    const AssetDragItem items[] = {Item<AnimationClip>("/Game/Move", FixedId(BlendId))};
    CHECK(bench.Accepts(items, EmptySpot, "Create Play Clip for Move"));
    const usize undos = bench.UndoCount();
    CHECK(!bench.DropAssets(items, EmptySpot) && bench.UndoCount() == undos);
    CHECK(bench.window.notices == 1 && ShowsAs(bench.window.detail, "Move could not be read"));
}

// 끄는 블렌드는 처음 한 번만 연다. 나갔다 들어오면 다시 읽는다.
TEST(EditorAnimation_GraphAssetDropOpensOnce) {
    DropBench bench;
    REQUIRE(bench.OpenMembers());
    const AssetDragItem items[] = {MoveBlend()};
    const auto drag = bench.DragAssets(items);
    REQUIRE(drag);
    const ui::DragEvent event = bench.AssetEvent(drag, EmptySpot);
    const auto isOpened = [&]() noexcept {
        return bench.assets.Packages().Find(FixedId(BlendId)) != nullptr;
    };
    const auto close = [&]() noexcept {
        return !isOpened() || bench.editing.ClosePackage(FixedId(BlendId), true);
    };
    REQUIRE(close());
    REQUIRE(bench.Canvas().OnDragOver(event) == ui::DragOverReply::Accept && isOpened());
    REQUIRE(close() && bench.Canvas().OnDragOver(event) == ui::DragOverReply::Accept);
    CHECK(!isOpened());
    bench.Canvas().OnDragLeave(event);
    REQUIRE(bench.Canvas().OnDragOver(event) == ui::DragOverReply::Accept);
    CHECK(isOpened());
}

// 닫은 창과 읽기 전용 그래프는 받지 않는다. 파라미터는 노드의 위에 놓이지 않는다.
TEST(EditorAnimation_GraphAssetDropStops) {
    DropBench bench;
    REQUIRE(bench.OpenMembers());
    AssetDocument* const document = bench.editing.FindDocument(bench.graphAsset);
    REQUIRE(document != nullptr);
    document->SetReadOnly(true);
    const AssetDragItem run[] = {Run()};
    const auto refused = bench.DragAssets(run);
    REQUIRE(refused);
    CHECK(bench.Canvas().OnDragOver(bench.AssetEvent(refused, EmptySpot)) ==
          ui::DragOverReply::Unhandled);
    CHECK(!bench.DropAssets(run, EmptySpot));
    document->SetReadOnly(false);
    CHECK(bench.Accepts({Run()}, EmptySpot, "Create Play Clip for Run"));
    const uint64 speed = bench.AddParameter("Speed");
    REQUIRE(speed != 0 && bench.AddFromMenu("Play Clip", NodeSpot));
    const Vec2 body = bench.BodyOf(bench.FindNode(AnimationClipNodeKey));
    const auto member = bench.Drag(speed, bench.graphAsset);
    REQUIRE(member);
    const ui::DragEvent event = bench.EventAt(member, body);
    CHECK(bench.Canvas().OnDragOver(event) == ui::DragOverReply::Unhandled);
    CHECK(!bench.Canvas().OnDrop(event));

    AnimationGraphAssetDropTarget target(bench.screen.allocator);
    CHECK(target.Start({}).Error() == ErrorCode::InvalidArgument);
    const AssetDragItem items[] = {Run()};
    const auto drag = bench.DragAssets(items);
    REQUIRE(drag);
    CHECK(target.Judge({.graph = bench.Canvas().Graph(), .point = {}},
                       bench.AssetEvent(drag, {})) == ui::DragOverReply::Unhandled);
}

TEST(EditorAnimation_GraphAssetFit) {
    DropBench bench;
    REQUIRE(bench.OpenCaller() &&
            bench.assets.Create<AnimationComposition>("/Game/Attack", AttackId) &&
            bench.assets.Change<AnimationComposition>(
                bench.assets.Asset(AttackId), [&](AnimationComposition& composition) noexcept {
                    return bench.assets.Packages().Registry().SetReference(
                        bench.assets.Packages().Access(), bench.assets.Asset(AttackId),
                        composition.skeleton, bench.assets.Asset(SkeletonId));
                }));
    EditorPackageSet& packages = bench.assets.Packages();
    // 열린 컴포지션과 블렌드의 스켈레톤도 읽는다.
    CHECK(UsesAnimationSkeleton(packages, FixedId(AttackId), FixedId(SkeletonId)));
    CHECK(!UsesAnimationSkeleton(packages, FixedId(AttackId), FixedId(OtherSkeletonId)));
    CHECK(UsesAnimationSkeleton(packages, FixedId(BlendId), FixedId(SkeletonId)));

    const auto fits = [&](AssetId asset, bool isGraph, uint64 skeleton) noexcept {
        return FitAnimationGraphAsset(
            packages, asset, isGraph,
            {.graph = bench.graphAsset, .skeleton = skeleton == 0 ? AssetId{} : FixedId(skeleton)},
            bench.screen.allocator);
    };
    CHECK(fits(FixedId(WalkId), false, SkeletonId) == AnimationGraphAssetFit::Fits);
    CHECK(fits(FixedId(WalkId), false, OtherSkeletonId) == AnimationGraphAssetFit::OtherSkeleton);
    CHECK(fits(FixedId(WalkId), false, 0) == AnimationGraphAssetFit::Fits);
    CHECK(fits(FixedId(GoneId), false, SkeletonId) == AnimationGraphAssetFit::Missing);
    CHECK(fits(bench.called, true, SkeletonId) == AnimationGraphAssetFit::Fits);
    CHECK(fits(bench.graphAsset, true, SkeletonId) == AnimationGraphAssetFit::Recursive);

    const auto graph = OpenAssetObject(packages, bench.graphAsset);
    REQUIRE(graph);
    CHECK(ReadAnimationGraphSkeleton(packages, graph.Value()) == FixedId(SkeletonId));
    REQUIRE(bench.SetSkeleton(0));
    CHECK(ReadAnimationGraphSkeleton(packages, graph.Value()).IsNull());
}

} // namespace rocks::editor::animation_graph_asset_drop_tests

#endif // ROCKS_WITH_EDITOR_DATA
