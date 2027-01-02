#pragma once

#include "GraphViewTestCommands.h"
#include "GraphViewTestShaper.h"
#include "../../../Runtime/NodeGraph/Tests/NodeGraphMutatorTestSupport.h"

#include <Core/Math/MathUtility.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphMutatorModel.h>
#include <UiCore/ManualClock.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Overlay.h>

// 그래프 캔버스 시험 대역이다(Docs/Design/NodeGraph 11.4절 NG5a·NG5b): 시험 도메인 표본 문서를
// GraphMutatorModel로 열고 창 없는 Application의 루트 Overlay(팝업 층 — 노드 생성 메뉴) 안 캔버스로
// 그린다(800 × 600, 글꼴 대역, 0초에서 시작하는 수동 시계 — 연결선 hover fade). 캔버스는 시험
// Generic 셋으로 편집 명령 목록을 쥔다(NG5f1 — 셸과 같은 단축키).
namespace rocks::editor::test {

inline constexpr Vec2 CanvasViewport{800, 600};
// CanvasBench::AddDisabledGate가 놓는 노드다.
inline constexpr Guid CanvasGateNode = nodegraph_test::Id(96);

// Strata.GraphEditor 셋의 명령 수다(정리·주석 16개, 그래프 이동 둘, 접기 둘, 보기 북마크 — 번호마다
// 셋, 모두 지우기).
inline constexpr usize GraphEditorCommandCount = 20 + GraphQuickJumpCount * 3 + 1;

struct CanvasBench {
    CanvasBench() noexcept
        : sample(env), ids(nodegraph_test::TestIdSeed, nodegraph_test::Id(0xCA7A5)),
          commands(env.allocator), app(env.allocator) {
    }

    bool Make() noexcept {
        if (!env.ready || !sample.ok) {
            return false;
        }

        auto made = GraphMutatorModel::TryMake(env.allocator, sample.document, sample.layout,
                                               env.registry, ids);
        auto madeShaper = SharedPtr<GraphViewTestShaper>::TryMake(env.allocator, env.allocator);
        if (!madeShaper) {
            return false;
        }

        shaper = madeShaper.Value();
        auto element = SharedPtr<GraphCanvas>::TryMake(env.allocator, env.allocator,
                                                       SharedPtr<ui::TextShaper>(shaper));
        auto overlay = SharedPtr<ui::Overlay>::TryMake(env.allocator, env.allocator);
        if (!made || !element || !overlay || !overlay.Value()->TryAddChild(element.Value())) {
            return false;
        }

        root = overlay.Value();

        model = made.Value();
        canvas = element.Value();
        if (!canvas->SetModel(model) || !commands.ok ||
            !canvas->SetCommands(&commands.generic, &commands.graphEditor, &commands.bindings)) {
            return false;
        }

        canvas->SetOnViewChanged(GraphCanvas::ViewChangedHandler::CreateLambda(
            [this](const GraphViewTransform& view) noexcept {
                (void)view;
                ++viewChanges;
            }));
        canvas->SetOnContextMenu(GraphCanvas::ContextMenuHandler::CreateLambda(
            [this](const GraphContextMenuContext& context) noexcept {
                ++menus;
                menuPoint = context.graphPoint;
                menuKind = context.kind;
            }));
        app.SetClock(clock.Function());
        app.SetRoot(root);
        return Paint();
    }

    // 통과 쌍이 없는 종류의 꺼진 노드를 놓고 SampleParamB의 값을 잇는다(Make 앞에서 부른다). 표본의
    // SampleToggle은 꺼졌어도 통과 쌍이 있어 닿은 선이 끈 모양이 아니다.
    bool AddDisabledGate() noexcept {
        using namespace nodegraph_test;
        const nodegraph::PinDescriptor pins[] = {InputPin(env.pinIn, TestFloatType, "In"),
                                                 OutputPin(env.pinOut, TestFloatType, "Out")};
        nodegraph::NodeTypeDescriptor gate;
        gate.type = env.Intern("Test.Gate");
        gate.staticPins = pins;
        gate.capabilities =
            nodegraph::DefaultNodeCapabilities | nodegraph::NodeCapabilities::AllowDisable;
        if (!env.registry.RegisterNodeType(env.domain, gate, ModuleLease())) {
            return false;
        }

        nodegraph::GraphNode node = MakeNode(env, CanvasGateNode, gate.type);
        node.enableState = nodegraph::NodeEnableState::Disabled;
        return sample.Main().nodes.TryPushBack(Move(node)) &&
               sample.layout.graphs[0].nodes.TryPushBack(
                   MakeLayout(env, CanvasGateNode, 200, 100)) &&
               sample.Main().edges.TryPushBack(GateEdge());
    }

    nodegraph::GraphEdge GateEdge() const noexcept {
        return nodegraph_test::MakeEdge(nodegraph_test::SampleParamB, env.pinValue, CanvasGateNode,
                                        env.pinIn);
    }

    // 호스트 프레임과 같은 순서다 — 합성 포인터 이동 뒤 배치·그리기(Docs/Design/UiToolkit 20.14절).
    bool Paint() noexcept {
        return static_cast<bool>(app.SynthesizePointerMoves()) &&
               static_cast<bool>(app.UpdatePaintCache(ui::Geometry::Root(CanvasViewport, {}), 1));
    }

    bool Pointer(ui::PointerEventType type, Vec2 at, input::MouseButton button,
                 float wheel = 0) noexcept {
        ui::PointerEvent event{type, at};
        event.button = button;
        event.wheel = wheel;
        return static_cast<bool>(app.RoutePointer(event));
    }

    bool Wheel(Vec2 at, float wheel) noexcept {
        return Pointer(ui::PointerEventType::Wheel, at, input::MouseButton::Left, wheel);
    }

    // graph 노드 측정 상자 합의 가운데다(전체 보기가 맞출 자리). extra(주석 상자 등)가 있으면 합에
    // 넣는다. 측정 전 노드가 있으면 비었다.
    Optional<Vec2> NodeBoxCenter(Guid graph, Optional<Box2<float>> extra = {}) noexcept {
        auto read = model->Read();
        if (!read) {
            return {};
        }

        Optional<Box2<float>> merged = extra;
        for (const nodegraph::Graph& candidate : read.Value().Document().graphs) {
            if (!(candidate.id == graph)) {
                continue;
            }

            for (const nodegraph::GraphNode& node : candidate.nodes) {
                const Optional<Box2<float>> bounds = canvas->NodeBounds(node.id);
                if (!bounds) {
                    return {};
                }

                merged = merged ? Box2<float>({math::Min(merged->min.x, bounds->min.x),
                                               math::Min(merged->min.y, bounds->min.y)},
                                              {math::Max(merged->max.x, bounds->max.x),
                                               math::Max(merged->max.y, bounds->max.y)})
                                : *bounds;
            }
        }

        if (!merged) {
            return {};
        }

        return merged->Center();
    }

    nodegraph_test::TestEnv env;
    nodegraph_test::Sample sample;
    nodegraph_test::SeededGraphIdSource ids;
    // 캔버스 명령 목록이 참조한다(캔버스보다 먼저 만들어 늦게 부서진다).
    GraphViewTestCommands commands;
    // app보다 먼저 만들어 늦게 부서진다(app이 시계 delegate를 쥔다).
    ui::ManualClock clock;
    SharedPtr<GraphMutatorModel> model;
    SharedPtr<GraphViewTestShaper> shaper;
    SharedPtr<GraphCanvas> canvas;
    SharedPtr<ui::Overlay> root;
    ui::Application app;
    uint32 viewChanges = 0;
    uint32 menus = 0;
    Vec2 menuPoint{};
    GraphContextMenuKind menuKind = GraphContextMenuKind::Empty;
};

} // namespace rocks::editor::test
