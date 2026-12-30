#pragma once

#include "GraphCanvasTestBench.h"

#include <GraphView/GraphNodeElement.h>
#include <GraphView/GraphVisualRegistry.h>
#include <NodeGraph/GraphValidation.h>
#include <NodeGraph/NodeTypeDescriptor.h>

// 상태 기계처럼 보이는 그래프의 시험 대역이다(Docs/Design/NodeGraph 11.4.23절). 테두리 노드 넷과 그
// 사이의 연결 노드 둘을 1:1 보기에 놓는다. 상태끼리 이으면 연결 노드가 생긴다.
//   Entry → A, A → [AToB] → B, B → [BToA] → A, Lone(이어지지 않음)
namespace rocks::editor::test::linked {

using namespace rocks::nodegraph;
using namespace rocks::nodegraph_test;

inline constexpr Guid Entry = Id(201);
inline constexpr Guid StateA = Id(202);
inline constexpr Guid StateB = Id(203);
inline constexpr Guid Lone = Id(204);
inline constexpr Guid AToB = Id(210);
inline constexpr Guid BToA = Id(211);
inline constexpr Guid LateNode = Id(212);

inline constexpr Vec2 PlaceEntry{64, 64};
inline constexpr Vec2 PlaceA{64, 256};
inline constexpr Vec2 PlaceB{416, 256};
inline constexpr Vec2 PlaceLone{416, 448};
// 연결 노드에 적힌 자리다. 화면은 이 자리를 쓰지 않는다.
inline constexpr Vec2 PlaceStale{640, 64};
// 화면 밖이다.
inline constexpr Vec2 PlaceLate{3200, 3200};
// 노드가 없는 패널 점이다.
inline constexpr Vec2 LinkedEmptyPoint{240, 560};
inline constexpr uint16 StateMaxEdges = 8;
inline constexpr float StateCorner = 7.0f;

// 상태끼리 이으면 연결 노드를 사이에 넣고, 연결 노드의 끝은 그대로 잇는다. 나머지는 기본 판정이다.
class LinkingSchema final : public GraphSchema {
public:
    explicit LinkingSchema(const TestEnv& env) noexcept : env_(env) {
    }

    Name Domain() const noexcept override {
        return env_.schema.Domain();
    }

    const PinTypeTable& PinTypes() const noexcept override {
        return env_.schema.PinTypes();
    }

    ConnectVerdict CanConnect(const GraphReadView& view,
                              const ConnectQuery& query) const noexcept override {
        const GraphNode* const from = view.FindNode(*query.graph, query.from.node);
        const GraphNode* const to = view.FindNode(*query.graph, query.to.node);
        if (from == nullptr || to == nullptr || from->type == link || to->type == link) {
            return GraphSchema::CanConnect(view, query);
        }

        return {.action = ConnectAction::MakeWithConversion, .conversionNodeType = link};
    }

    Name link;

private:
    const TestEnv& env_;
};

struct LinkedBench {
    LinkedBench() noexcept : linking(bench.env) {
        ok = RegisterTypes() && BuildDocument();
    }

    ~LinkedBench() {
        bench.env.schema.extension = nullptr;
    }

    LinkedBench(const LinkedBench&) = delete;
    LinkedBench& operator=(const LinkedBench&) = delete;

    bool RegisterTypes() noexcept {
        TestEnv& env = bench.env;
        state = env.Intern("Test.LinkedState");
        entry = env.Intern("Test.LinkedEntry");
        link = env.Intern("Test.LinkedLink");

        PinDescriptor in = InputPin(env.pinIn, TestFloatType, "In");
        in.maxEdges = StateMaxEdges;
        const PinDescriptor statePins[] = {in, OutputPin(env.pinOut, TestFloatType, "Out")};
        NodeTypeDescriptor stateType;
        stateType.type = state;
        stateType.staticPins = statePins;
        stateType.menu.displayName = "State";
        stateType.capabilities = DefaultNodeCapabilities | NodeCapabilities::AllowDisable;

        const PinDescriptor entryPins[] = {OutputPin(env.pinOut, TestFloatType, "Out")};
        NodeTypeDescriptor entryType;
        entryType.type = entry;
        entryType.staticPins = entryPins;
        entryType.menu.displayName = "Entry";

        const PinDescriptor linkPins[] = {InputPin(env.pinIn, TestFloatType, "From"),
                                          OutputPin(env.pinOut, TestFloatType, "To")};
        NodeTypeDescriptor linkType;
        linkType.type = link;
        linkType.staticPins = linkPins;
        linkType.menu.displayName = "Link";
        linkType.capabilities = DefaultNodeCapabilities | NodeCapabilities::RequiresBothEnds;
        if (!env.ready || !env.Register(stateType) || !env.Register(entryType) ||
            !env.Register(linkType)) {
            return false;
        }

        linking.link = link;
        env.schema.extension = &linking;

        auto made = SharedPtr<GraphVisualRegistry>::TryMake(env.allocator, env.allocator);
        if (!made) {
            return false;
        }

        visuals = made.Value();
        GraphDomainVisuals domain;
        domain.domain = env.domain;
        GraphNodeShape border;
        border.form = GraphNodeForm::Border;
        border.cornerRadius = StateCorner;
        border.icon = ui::VectorImageKey::FromPath("GraphView/FindNode");
        GraphNodeShape arrow;
        arrow.form = GraphNodeForm::Link;
        arrow.icon = ui::VectorImageKey::FromPath("GraphView/PinFlow");
        return visuals->RegisterDomain(domain) &&
               visuals->SetNodeShape(env.domain, state, border) &&
               visuals->SetNodeShape(env.domain, entry, border) &&
               visuals->SetNodeShape(env.domain, link, arrow);
    }

    bool BuildDocument() noexcept {
        TestEnv& env = bench.env;
        Sample& sample = bench.sample;
        while (sample.document.graphs.Size() > 1) {
            (void)sample.document.graphs.TryPopBack();
        }

        while (sample.layout.graphs.Size() > 1) {
            (void)sample.layout.graphs.TryPopBack();
        }

        sample.Main().nodes.Clear();
        sample.Main().edges.Clear();
        GraphLayout& layout = sample.layout.graphs[0];
        layout.nodes.Clear();
        layout.comments.Clear();
        layout.bookmarks.Clear();
        return AddNode(Entry, entry, PlaceEntry) && AddNode(StateA, state, PlaceA) &&
               AddNode(StateB, state, PlaceB) && AddNode(Lone, state, PlaceLone) &&
               AddNode(AToB, link, PlaceStale) && AddNode(BToA, link, PlaceStale) &&
               AddEdge(Entry, StateA) && AddEdge(StateA, AToB) && AddEdge(AToB, StateB) &&
               AddEdge(StateB, BToA) && AddEdge(BToA, StateA) && env.ready;
    }

    // Start 앞에서 문서를 더 바꿀 때 쓴다.
    bool AddNode(Guid id, Name type, Vec2 place) noexcept {
        TestEnv& env = bench.env;
        return bench.sample.Main().nodes.TryPushBack(MakeNode(env, id, type)) &&
               bench.sample.layout.graphs[0].nodes.TryPushBack(
                   MakeLayout(env, id, place.x, place.y));
    }

    bool AddEdge(Guid from, Guid to) noexcept {
        const TestEnv& env = bench.env;
        return static_cast<bool>(
            bench.sample.Main().edges.TryPushBack(MakeEdge(from, env.pinOut, to, env.pinIn)));
    }

    bool RemoveEdge(Guid from, Guid to) noexcept {
        Array<GraphEdge>& edges = bench.sample.Main().edges;
        for (usize at = 0; at < edges.Size(); ++at) {
            if (edges[at].fromNode == from && edges[at].toNode == to) {
                return static_cast<bool>(edges.TryRemoveAt(at));
            }
        }

        return false;
    }

    bool Start() noexcept {
        TestEnv& env = bench.env;
        if (!ok || !CanonicalizeGraphDocument(bench.sample.document, &bench.sample.layout,
                                              env.names, env.allocator)) {
            return false;
        }

        if (!bench.Make()) {
            return false;
        }

        bench.canvas->SetVisuals(visuals);
        bench.canvas->SetView(GraphViewTransform{});
        return bench.Paint();
    }

    GraphCanvas& Canvas() noexcept {
        return *bench.canvas;
    }

    const GraphNodeElement* Node(Guid node) noexcept {
        return bench.canvas->FindNodeElement(node);
    }

    // 본문 가운데의 패널 점이다(없으면 (-1, -1)).
    Vec2 Body(Guid node) noexcept {
        const GraphNodeElement* element = Node(node);
        return element != nullptr
                   ? bench.canvas->View().GraphToPanel(element->GraphPosition() +
                                                       element->Layout().inside.Center())
                   : Vec2{-1, -1};
    }

    // 왼쪽 테두리 가운데의 패널 점이다.
    Vec2 Border(Guid node) noexcept {
        const GraphNodeElement* element = Node(node);
        return element != nullptr ? bench.canvas->View().GraphToPanel(
                                        element->GraphPosition() +
                                        Vec2{bench.canvas->NodeStyle().borderNodeWidth * 0.5f,
                                             element->Layout().size.y * 0.5f})
                                  : Vec2{-1, -1};
    }

    bool Down(Vec2 at, uint8 clicks = 1) noexcept {
        ui::PointerEvent event{ui::PointerEventType::Down, at};
        event.button = input::MouseButton::Left;
        event.clickCount = clicks;
        return static_cast<bool>(bench.app.RoutePointer(event)) && bench.Paint();
    }

    bool Move(Vec2 at) noexcept {
        return bench.Pointer(ui::PointerEventType::Move, at, input::MouseButton::Left) &&
               bench.Paint();
    }

    bool Up(Vec2 at) noexcept {
        return bench.Pointer(ui::PointerEventType::Up, at, input::MouseButton::Left) &&
               bench.Paint();
    }

    bool Click(Vec2 at, uint8 clicks = 1) noexcept {
        return Down(at, clicks) && Up(at);
    }

    bool Drag(Vec2 from, Vec2 to) noexcept {
        return Down(from) && Move(to) && Up(to);
    }

    bool Key(input::Key key, bool down) noexcept {
        return static_cast<bool>(bench.app.RouteKey(0, down ? input::InputEvent::KeyDown(key)
                                                            : input::InputEvent::KeyUp(key)));
    }

    // 핀 목록이 실패하는 종류를 늦게 등록해 모델을 읽기 전용으로 만든다. Start 앞에서
    // AddLateNode를 불러 두어야 한다.
    bool AddLateNode() noexcept {
        late = bench.env.Intern("Test.LinkedLate");
        return AddNode(LateNode, late, PlaceLate);
    }

    bool MakeReadOnly() noexcept {
        NodeTypeDescriptor type;
        type.type = late;
        type.dynamicPins = &FailPins;
        return bench.env.registry.RegisterNodeType(bench.env.domain, type, ModuleLease()) &&
               bench.model->IsReadOnly() && bench.Paint();
    }

    static Result<void> FailPins(const DynamicPinsInput& input, PinList& out) noexcept {
        (void)input;
        (void)out;
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    usize NodeCount() noexcept {
        auto read = bench.model->Read();
        return read ? read.Value().Document().graphs[0].nodes.Size() : 0;
    }

    usize EdgeCount() noexcept {
        auto read = bench.model->Read();
        return read ? read.Value().Document().graphs[0].edges.Size() : 0;
    }

    // 문서에 적힌 노드의 자리다(없으면 비었다).
    Optional<Vec2> Stored(Guid node) noexcept {
        auto read = bench.model->Read();
        if (!read) {
            return {};
        }

        for (const NodeLayout& candidate : read.Value().Layout().graphs[0].nodes) {
            if (candidate.node == node) {
                return candidate.position;
            }
        }

        return {};
    }

    bool FeedbackSays(StringView text) noexcept {
        for (usize index = 0; index < bench.canvas->ConnectFeedbackCount(); ++index) {
            if (bench.canvas->ConnectFeedbackText(index).SourcePattern() == text) {
                return true;
            }
        }

        return false;
    }

    // 문서보다 먼저 만들어 늦게 부서진다.
    CanvasBench bench;
    LinkingSchema linking;
    SharedPtr<GraphVisualRegistry> visuals;
    Name state;
    Name entry;
    Name link;
    Name late;
    bool ok = false;
};

} // namespace rocks::editor::test::linked
