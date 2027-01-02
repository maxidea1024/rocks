// 편집기에서 Subgraph를 쓰는 시험이다(Docs/Design/Foliage 21.10절): 끌어 놓기, 제목, 핀 맞추기, 값
// 바꾸기, 출력 고르기, 안쪽 그래프로 가기와 안쪽 문제.
#include "../Private/Graph/PlantGraphMessages.h"
#include "../Private/Instance/PlantOverrideEditing.h"
#include "../Private/Parameters/PlantParameterEditing.h"
#include "../Private/Session/PlantNodeOutputs.h"
#include "../Private/Subgraph/PlantSubgraphView.h"
#include "../Private/Window/PlantGraphOutputMenu.h"
#include "PlantInspectorTestSupport.h"

#include <Base/Compiler.h>
#include <Core/Text/StringBuilder.h>
#include <EditorFramework/DragDrop/AssetDragOperation.h>
#include <GraphView/GraphDisplayName.h>
#include <ObjectSerialization/StructRecord.h>
#include <PlantGraph/Nodes/PlantPointScatterSettings.generated.h>
#include <PlantGraph/Nodes/PlantPointScatterSettings.h>
#include <PlantGraph/Subgraph/PlantGraphPinSettings.generated.h>
#include <PlantGraph/Subgraph/PlantGraphPinSettings.h>
#include <PlantGraph/Subgraph/PlantSubgraphSettings.h>
#include <PlantGraphTools/Graph/PlantNodeType.h>
#include <PlantGraphTools/Subgraph/PlantSubgraphNodes.h>
#include <PlantGraphTools/Subgraph/PlantSubgraphRecord.h>
#include <UiFramework/Controls/NumericEntryBox.h>
#include <UiFramework/Controls/SpinBox.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Menus/MenuRow.h>
#include <UiFramework/Text/PlainLabel.h>

#if ROCKS_WITH_EDITOR_DATA

namespace rocks::test::plant_subgraph_view_file {

using namespace rocks::plant;
using namespace rocks::plant_graph_editor_test;

namespace {

constexpr StringView OuterPath = "/Game/Plants/PG_Outer";
constexpr TextLiteral InsideEditTitle = Loc("PlantSubgraphViewTests.EditInside", "Edit Inside");
constexpr Guid SubgraphCountId{9, 1};

bool CollectMenuRows(ui::Element& root, Array<ui::MenuRow*>& rows) noexcept {
    if (auto* const row = ui::ElementCast<ui::MenuRow>(&root)) {
        return rows.TryPushBack(row).IsOk();
    }

    for (usize index = 0; index < root.ChildCount(); ++index) {
        if (!CollectMenuRows(*root.ChildAt(index), rows)) {
            return false;
        }
    }

    return true;
}

// 뼈대(Trunk)와 메시(Body)를 내고 점의 수를 밖으로 낸 그래프와, 그것을 넣을 바깥 그래프의 창이다.
struct SubgraphViewScene : PlantInspectorScene {
    explicit SubgraphViewScene(const char* project) noexcept
        : PlantInspectorScene(project, "plant-subgraph-view-engine"), countRow(allocator) {
        ready = ready && countRow.TryAppendFormat("Value.{}", SubgraphCountId) && Register() &&
                OpenNew() && BuildInside() && Settle();
        inside = asset;
        insideDocument = opened;
        ready = ready && ExposeCount();
        CloseContent();
        if (ready) {
            auto made =
                registration.Create({.path = OuterPath, .type = ObjectTypeIdOf<PlantGraph>()});
            ready = made.IsOk();
            outer = made ? made.Value() : AssetId{};
        }

        ready = ready && OpenWindow(outer) && Settle();
        details = madeViews < 2 ? 0 : madeViews - 2;
    }

    // type이면서 except가 아닌 노드다.
    Guid FindOther(StringView type, Guid except) noexcept {
        auto read = window->Canvas()->Model()->Read();
        const nodegraph::Graph* const graph =
            read ? read.Value().View().FindGraph(window->Canvas()->Graph()) : nullptr;
        for (usize at = 0; graph != nullptr && at < graph->nodes.Size(); ++at) {
            if (graph->nodes[at].type == Intern(type) && graph->nodes[at].id != except) {
                return graph->nodes[at].id;
            }
        }

        return {};
    }

    bool SavePin(StringView name, PlantPinType type, int32 priority, Array<uint8>& out) noexcept {
        PlantGraphPinSettings settings(allocator);
        settings.type = type;
        settings.sortPriority = priority;
        auto lease = env.types.AcquireValueType(GeneratedType<PlantGraphPinSettings>::Id(),
                                                TypeKind::Struct);
        if (!lease || !settings.name.TryAssign(name)) {
            return false;
        }

        auto saved = SaveStructRecord(allocator, Packages().Registry(), Packages().Access(),
                                      lease.Value(), &settings);
        if (!saved) {
            return false;
        }

        out = Move(saved.Value());
        return true;
    }

    bool SetPin(Guid node, StringView name, PlantPinType type, int32 priority) noexcept {
        Array<uint8> record(allocator);
        nodegraph::GraphCommandList edit(allocator);
        return SavePin(name, type, priority, record) &&
               edit.SetNodeProperties(window->Canvas()->Graph(), node, record.View()) &&
               window->Canvas()->Model()->Execute(edit, Text::FromValue("Set Pin")).IsSuccess();
    }

    bool BuildInside() noexcept {
        if (!AddFromMenu("Graph Output")) {
            return false;
        }

        trunk = FindNode(PlantGraphOutputNodeType);
        if (!SetPin(trunk, "Trunk", PlantPinType::Skeleton, 0) || !AddFromMenu("Graph Output")) {
            return false;
        }

        body = FindOther(PlantGraphOutputNodeType, trunk);
        if (!SetPin(body, "Body", PlantPinType::Mesh, 1) || !AddFromMenu("Mesh Builder")) {
            return false;
        }

        builder = FindNode("Plant.MeshBuilder");
        scatter = FindNode(PlantPointScatterNode);
        const Guid seeds = FindNode(PlantSeedGeneratorNode);
        return Connect(seeds, PlantNodeOutputPin, trunk, PlantGraphOutputPin) &&
               Connect(seeds, PlantNodeOutputPin, builder, "Skeleton") &&
               Connect(builder, PlantNodeOutputPin, body, PlantGraphOutputPin);
    }

    // 안쪽 그래프를 저장하지 않고 고친다.
    template <class Edit>
    bool EditInside(Edit&& edit) noexcept {
        auto object = Packages().Registry().FindChild(Packages().Access(),
                                                      Packages().Find(inside)->package, "");
        if (!object) {
            return false;
        }

        PlantParameterEditing editing;
        editing.Connect({.packages = &Packages(),
                         .commands = &edits,
                         .document = insideDocument,
                         .graph = object.Value()});
        bool isMade = false;
        const auto done = editing.Change(
            InsideEditTitle,
            PlantParameterEditing::Edit::CreateLambda([&](PlantGraph& graph) noexcept {
                isMade = edit(graph);
                return Result<bool>::Success(isMade);
            }));
        editing.Release();
        return done.IsOk() && isMade;
    }

    bool ExposeCount() noexcept {
        return EditInside([&](PlantGraph& graph) noexcept {
            PlantGraphParameter count(graph.parameters.GetAllocator());
            count.id = SubgraphCountId;
            count.type = PlantParameterType::Integer;
            count.number = 1;
            count.minimum = 1;
            count.maximum = 8;
            PlantParameterTarget target(graph.parameters.GetAllocator());
            target.node = scatter;
            PropertyBindingSegment segment;
            for (const FieldSchema& field :
                 GeneratedType<PlantPointScatterSettings>::Schema().fields) {
                if (StringView(field.name.Data(), field.name.Size()) == "count") {
                    segment.field = field.id;
                }
            }

            return count.name.TryAssign("Trees") && target.path.TryPushBack(segment) &&
                   count.targets.TryPushBack(Move(target)) &&
                   graph.parameters.TryPushBack(Move(count));
        });
    }

    // 안쪽 그래프의 Body를 name으로 바꾼다.
    bool RenameBody(StringView name) noexcept {
        Array<uint8> record(allocator);
        return SavePin(name, PlantPinType::Mesh, 1, record) &&
               EditInside([&](PlantGraph& graph) noexcept {
                   for (nodegraph::Graph& inner : graph.document.graphs) {
                       for (nodegraph::GraphNode& node : inner.nodes) {
                           if (node.id == body) {
                               node.properties.bytes.Clear();
                               return node.properties.bytes.TryAppend(record.View()).IsOk();
                           }
                       }
                   }

                   return false;
               });
    }

    ui::DragEvent DragGraph(AssetId id) noexcept {
        auto made = SharedPtr<editor::AssetDragOperation>::TryMake(allocator, allocator, nullptr);
        const editor::AssetDragItem item{
            .path = "/Game/A", .asset = id, .type = ObjectTypeIdOf<PlantGraph>()};
        CHECK(made && made.Value()->Initialize(Span<const editor::AssetDragItem>(&item, 1),
                                               Text::FromValue("A")));
        ui::DragEvent event;
        event.operation =
            made ? SharedPtr<ui::DragOperation>(made.Value()) : SharedPtr<ui::DragOperation>();
        return event;
    }

    // 캔버스의 빈 자리 위로 끈다. 빈 자리가 없으면 Unhandled다.
    ui::DragOverReply DragOverEmpty(ui::DragEvent& event) noexcept {
        editor::GraphCanvas& canvas = *window->Canvas();
        for (float y = 30.0f; y < 400.0f; y += 40.0f) {
            for (float x = 30.0f; x < 400.0f; x += 40.0f) {
                event.pointer = {ui::PointerEventType::Move,
                                 canvas.GetGeometry().render.Apply(Vec2{x, y})};
                const ui::DragOverReply reply = canvas.OnDragOver(event);
                if (reply != ui::DragOverReply::Unhandled) {
                    return reply;
                }
            }
        }

        return ui::DragOverReply::Unhandled;
    }

    // 안쪽 그래프를 놓아 만든 노드를 고른 채로 둔다.
    bool DropInside() noexcept {
        ui::DragEvent event = DragGraph(inside);
        if (DragOverEmpty(event) != ui::DragOverReply::Accept || !window->Canvas()->OnDrop(event)) {
            return false;
        }

        subgraph = FindNode(PlantSubgraphNodeType);
        return subgraph != Guid{} && Select(subgraph);
    }

    template <class Reader>
    bool ReadSubgraph(Reader&& reader) noexcept {
        auto read = window->Canvas()->Model()->Read();
        const nodegraph::Graph* const graph =
            read ? read.Value().View().FindGraph(window->Canvas()->Graph()) : nullptr;
        const nodegraph::GraphNode* const node =
            graph != nullptr ? read.Value().View().FindNode(*graph, subgraph) : nullptr;
        PlantSubgraphSettings settings(allocator);
        if (node == nullptr ||
            !LoadPlantSubgraph(Packages().Registry(), Packages().Access(), *node, settings)) {
            return false;
        }

        reader(settings);
        return true;
    }

    bool HasOutputs(StringView first, StringView second) noexcept {
        bool isSame = false;
        return ReadSubgraph([&](const PlantSubgraphSettings& settings) noexcept {
                   isSame = settings.outputs.Size() == 2 &&
                            settings.outputs[0].name.View() == first &&
                            settings.outputs[1].name.View() == second;
               }) &&
               isSame;
    }

    // 노드에 적은 점의 수다. 적지 않았으면 -1이다.
    double CountOf() noexcept {
        double number = -1.0;
        CHECK(ReadSubgraph([&](const PlantSubgraphSettings& settings) noexcept {
            for (const PlantParameterOverride& value : settings.overrides) {
                number = value.id == SubgraphCountId ? value.number : number;
            }
        }));
        return number;
    }

    bool UndoOnce() noexcept {
        return window->Canvas()->Model()->Undo().IsSuccess() && Settle();
    }

    // 에셋을 여는 것을 가로채 openedAsset에 적는다.
    bool WatchOpening() noexcept {
        auto made =
            kinds.SetFallbackOpener(editor::AssetOpener::CreateLambda([this](AssetId id) noexcept {
                openedAsset = id;
                return Result<void>::Success();
            }));
        if (!made) {
            return false;
        }

        opener = Move(made.Value());
        return true;
    }

    StringBuilder<> countRow;
    editor::AssetKindToken opener;
    AssetId openedAsset{};
    AssetId inside{};
    AssetId outer{};
    editor::EditDocument* insideDocument = nullptr;
    Guid trunk{};
    Guid body{};
    Guid builder{};
    Guid scatter{};
    Guid subgraph{};
    usize details = 0;
};

} // namespace

// 끌어 놓은 그래프는 핀을 갖춘 노드가 되고 되돌리기 하나다. 자신을 다시 쓰게 되면 받지 않는다.
TEST(PlantSubgraphView_DropsAGraph) {
    SubgraphViewScene scene("plant-subgraph-drop");
    REQUIRE(scene.ready);
    ui::DragEvent self = scene.DragGraph(scene.outer);
    CHECK(scene.DragOverEmpty(self) == ui::DragOverReply::Reject);
    CHECK(!scene.window->Canvas()->OnDrop(self));
    ui::DragEvent unknown = scene.DragGraph(AssetId{Guid{9, 9}});
    CHECK(scene.DragOverEmpty(unknown) == ui::DragOverReply::Reject);
    CHECK(scene.FindNode(PlantSubgraphNodeType) == Guid{});

    REQUIRE(scene.DropInside());
    CHECK(scene.HasOutputs("Trunk", "Body"));
    CHECK(scene.window->ViewedNode() == scene.subgraph && scene.IsCurrent());
    REQUIRE(scene.UndoOnce());
    CHECK(scene.FindNode(PlantSubgraphNodeType) == Guid{});
}

// 두 그래프를 건너 자신에 닿는 것도 받지 않는다.
TEST(PlantSubgraphView_RejectsALoop) {
    SubgraphViewScene scene("plant-subgraph-loop");
    REQUIRE(scene.ready);
    Array<uint8> record(scene.allocator);
    PlantSubgraphSettings settings(scene.allocator);
    REQUIRE(settings.graph.TryAssign(scene.outer, StringView()) &&
            SavePlantSubgraph(scene.Packages().Registry(), scene.Packages().Access(), settings,
                              record));
    const Name type = scene.Intern(PlantSubgraphNodeType);
    REQUIRE(scene.EditInside([&](PlantGraph& graph) noexcept {
        nodegraph::GraphNode node(graph.document.graphs.GetAllocator());
        node.id = Guid{9, 2};
        node.type = type;
        return node.properties.bytes.TryAppend(record.View()) &&
               graph.document.graphs[0].nodes.TryPushBack(Move(node));
    }));
    ui::DragEvent event = scene.DragGraph(scene.inside);
    CHECK(scene.DragOverEmpty(event) == ui::DragOverReply::Reject);
}

TEST(PlantSubgraphView_TitleIsTheGraphName) {
    SubgraphViewScene scene("plant-subgraph-title");
    REQUIRE(scene.ready && scene.DropInside());
    const editor::GraphCanvas& canvas = *scene.window->Canvas();
    String title(scene.allocator);
    {
        auto read = canvas.Model()->Read();
        REQUIRE(read);
        const nodegraph::GraphReadView view = read.Value().View();
        const nodegraph::Graph* const graph = view.FindGraph(canvas.Graph());
        REQUIRE(graph != nullptr);
        REQUIRE(editor::ReadGraphNodeDisplayName(view, *view.FindNode(*graph, scene.subgraph),
                                                 canvas.PinPresenter().Get(), scene.allocator,
                                                 title));
    }

    CHECK(StringView(PlantGraphPath).EndsWith(title.View()) && title.View().StartsWith("PG_"));
}

// 안쪽 그래프의 핀이 바뀌면 노드를 맞추고, 되돌리면 다시 바뀔 때까지 그대로 둔다.
TEST(PlantSubgraphView_FollowsThePins) {
    SubgraphViewScene scene("plant-subgraph-pins");
    REQUIRE(scene.ready && scene.DropInside());
    REQUIRE(scene.RenameBody("Wood") && scene.Settle());
    CHECK(scene.HasOutputs("Trunk", "Wood"));
    REQUIRE(scene.UndoOnce());
    CHECK(scene.HasOutputs("Trunk", "Body"));
    REQUIRE(scene.RenameBody("Stem") && scene.Settle());
    CHECK(scene.HasOutputs("Trunk", "Stem"));
}

// 그래프가 낸 값을 노드에서 바꾸면 그 노드에만 적고 다시 계산한다.
TEST(PlantSubgraphView_SetsAValue) {
    SubgraphViewScene scene("plant-subgraph-value");
    REQUIRE(scene.ready && scene.DropInside());
    // 적은 목록 자체는 보이지 않는다.
    CHECK(scene.Find(scene.details, "overrides") == 0);
    const SharedPtr<ui::Element> cell = scene.Cell(scene.details, scene.countRow.View());
    ui::NumericEntryBox* const box = FindElement<ui::NumericEntryBox>(cell.Get());
    REQUIRE(box != nullptr && box->Spin() != nullptr);
    CHECK(box->Value() == Optional<double>(1.0) && scene.CountOf() == -1.0);
    const uint64 job = scene.window->Session()->Shown()->job;
    REQUIRE(box->Spin()->PerformAccessibleAction(ui::AccessibleAction::SetNumber, {.number = 3}) &&
            scene.Settle());
    CHECK(scene.CountOf() == 3.0 && scene.window->Session()->Shown()->job != job);
    REQUIRE(scene.UndoOnce());
    CHECK(scene.CountOf() == -1.0 && box->Value() == Optional<double>(1.0));

    // 안쪽에서 값을 지우면 줄도 없어진다.
    REQUIRE(scene.EditInside([](PlantGraph& graph) noexcept {
        graph.parameters.Clear();
        return true;
    }) && scene.Settle());
    CHECK(scene.Find(scene.details, scene.countRow.View()) == 0);
    CHECK(scene.Find(scene.details, "Note") != 0);
}

// 끌기는 되돌리기 하나이고, 취소하면 처음과 같다.
TEST(PlantSubgraphView_DraggingAValueIsOneUndo) {
    SubgraphViewScene scene("plant-subgraph-drag");
    REQUIRE(scene.ready && scene.DropInside());
    PlantOverrideEditing& values = scene.window->Subgraphs().Values();
    values.BeginDrag(SubgraphCountId, PlantParameterType::Integer, 1);
    REQUIRE(values.IsDragging());
    CHECK(values.SetNumber(SubgraphCountId, PlantParameterType::Integer, 4));
    scene.Step();
    CHECK(values.SetNumber(SubgraphCountId, PlantParameterType::Integer, 5));
    scene.Step();
    CHECK(values.IsDragging() && scene.CountOf() == 5.0);
    values.EndDrag(6);
    CHECK(!values.IsDragging() && scene.CountOf() == 6.0);
    REQUIRE(scene.Settle());
    REQUIRE(scene.UndoOnce());
    CHECK(scene.CountOf() == -1.0);

    values.BeginDrag(SubgraphCountId, PlantParameterType::Integer, 1);
    CHECK(values.SetNumber(SubgraphCountId, PlantParameterType::Integer, 4));
    values.CancelDrag();
    REQUIRE(scene.Settle());
    CHECK(scene.CountOf() == -1.0 && scene.opened->OpenDrags() == 0);

    // 끄는 중에 창을 닫아도 열린 끌기가 남지 않는다.
    values.BeginDrag(SubgraphCountId, PlantParameterType::Integer, 1);
    scene.CloseContent();
    CHECK(scene.opened->OpenDrags() == 0);
}

// 출력이 여럿이면 첫 출력을 보이고 메뉴에서 고른 것을 보인다. 다른 노드를 보면 잊는다.
TEST(PlantSubgraphView_ChoosesAnOutput) {
    SubgraphViewScene scene("plant-subgraph-output");
    REQUIRE(scene.ready && scene.DropInside() && scene.IsCurrent());
    PlantNodeOutputs outputs(scene.allocator);
    REQUIRE(scene.window->ListOutputs(outputs) && outputs.items.Size() == 2);
    CHECK(outputs.Choose({}) == outputs.items[0].pin);
    CHECK(outputs.Choose(outputs.items[1].pin) == outputs.items[1].pin);
    CHECK(scene.window->Session()->Shown()->value.Is(PlantPinType::Skeleton));

    auto context = SharedPtr<ui::MenuContext>::TryMake(
        scene.allocator, scene.allocator, scene.app,
        ui::MenuLabelFactory::CreateLambda(
            [&scene](const Text& text, const ui::FontStyle& font) noexcept {
                return ui::MakeStyledLabel(scene.allocator, SharedPtr<ui::TextShaper>(scene.shaper),
                                           text, font);
            }));
    REQUIRE(context);
    Array<ui::MenuRow*> rows(scene.allocator);
    const auto fill = [&](SharedPtr<ui::MenuPanel>& panel) noexcept {
        ui::MenuBuilder menu(context.Value(), nullptr);
        if (!FillPlantGraphOutputMenu(scene.allocator, scene.window, menu)) {
            return false;
        }

        auto made = menu.MakePanel();
        panel = made ? Move(made.Value()) : SharedPtr<ui::MenuPanel>();
        rows.Clear();
        return panel && CollectMenuRows(*panel, rows);
    };
    SharedPtr<ui::MenuPanel> panel;
    REQUIRE(fill(panel) && rows.Size() == 2);
    rows[1]->Invoke();
    REQUIRE(scene.Settle());
    CHECK(scene.IsCurrent() && scene.window->ViewedOutput() == outputs.items[1].pin);
    CHECK(scene.window->Session()->Shown()->value.Is(PlantPinType::Mesh));

    // 출력이 하나인 노드에는 메뉴가 없다.
    REQUIRE(scene.Select(scene.FindNode(PlantSeedGeneratorNode)));
    CHECK(scene.window->ViewedOutput().IsNone());
    REQUIRE(fill(panel));
    CHECK(rows.IsEmpty());
}

// 두 번 누르면 안쪽 그래프를 연다. 안쪽 문제는 Subgraph 노드에 보이고 줄을 열면 안쪽으로 간다.
TEST(PlantSubgraphView_OpensTheInside) {
    SubgraphViewScene scene("plant-subgraph-open");
    REQUIRE(scene.ready && scene.WatchOpening() && scene.DropInside());
    scene.window->Subgraphs().Enter(scene.subgraph);
    CHECK(scene.openedAsset == scene.inside);

    scene.openedAsset = {};
    CHECK(scene.window->Messages()->Count() == 0);
    // 뼈대로 가는 연결을 모두 끊는다.
    REQUIRE(scene.EditInside([](PlantGraph& graph) noexcept {
        graph.document.graphs[0].edges.Clear();
        return true;
    }) && scene.Settle());
    REQUIRE(scene.window->Messages()->Count() == 1);
    CHECK(scene.window->Messages()->CanOpen(0));
    const_cast<PlantGraphMessages*>(scene.window->Messages())->Open(0);
    CHECK(scene.openedAsset == scene.inside);
}

} // namespace rocks::test::plant_subgraph_view_file

#endif // ROCKS_WITH_EDITOR_DATA
