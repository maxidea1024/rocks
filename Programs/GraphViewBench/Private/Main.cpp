#include "../../../Engine/Source/Editor/GraphView/Tests/GraphViewTestShaper.h"
#include "BenchGraph.h"

#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphMutatorModel.h>
#include <Launch/EntryPoint.h>
#include <Localization/Text.h>
#include <Localization/TextContext.h>
#include <Platform/Clock.h>
#include <UiCore/ManualClock.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Overlay.h>
#include <stdio.h>

// 그래프 캔버스 비용 측정 도구다(Docs/Design/NodeGraph 11.4.16절 NG6f, 11.3절 성능 목표). 창 없는
// Application에 캔버스를 두고 노드 1,000·5,000·20,000개 문서에서 한 프레임 일을 잰다. 글꼴은 고정
// 폭 대역이라 글자 나누기 비용은 들지 않는다.
//
// 사용: GraphViewBench [--nodes N]
namespace rocks::graph_view_bench {

namespace {

using editor::GraphCanvas;
using editor::GraphMutatorModel;
using editor::GraphViewTransform;
using editor::test::GraphViewTestShaper;
using ui::PointerEventType;

constexpr Vec2 BenchViewport{1600, 900};
constexpr uint32 BenchSizes[] = {1000, 5000, 20000};
constexpr uint32 Frames = 40;
// 여럿 끌기의 노드 수다.
constexpr uint32 DraggedNodes = 100;
constexpr float DragStep = 16;
constexpr int32 FarZoomSteps = -9;

double Milliseconds(uint64 nanoseconds) noexcept {
    return static_cast<double>(nanoseconds) * 1e-6;
}

// 되풀이 측정의 표본이다.
struct Samples {
    explicit Samples(Allocator& allocator) noexcept : values(allocator) {
    }

    // 표본의 가운데 값과 가장 큰 값을 쓴다.
    void Print(const char* name) noexcept {
        for (usize index = 1; index < values.Size(); ++index) {
            const uint64 value = values[index];
            usize at = index;
            for (; at > 0 && values[at - 1] > value; --at) {
                values[at] = values[at - 1];
            }

            values[at] = value;
        }

        if (values.IsEmpty()) {
            printf("  %-34s no samples\n", name);
            return;
        }

        printf("  %-34s median %9.3f ms, worst %9.3f ms\n", name,
               Milliseconds(values[values.Size() / 2]), Milliseconds(values.Last()));
        fflush(stdout);
    }

    Array<uint64> values;
};

struct Bench {
    explicit Bench(Allocator& memory, uint32 nodeCount) noexcept
        : allocator(memory), graph(memory, nodeCount), app(memory) {
    }

    bool Open() noexcept {
        auto made = GraphMutatorModel::TryMake(allocator, graph.document, graph.layout,
                                               graph.registry, graph.ids);
        auto shaper = SharedPtr<GraphViewTestShaper>::TryMake(allocator, allocator);
        if (!graph.ok || !made || !shaper) {
            return false;
        }

        auto element = SharedPtr<GraphCanvas>::TryMake(allocator, allocator,
                                                       SharedPtr<ui::TextShaper>(shaper.Value()));
        auto overlay = SharedPtr<ui::Overlay>::TryMake(allocator, allocator);
        if (!element || !overlay || !overlay.Value()->TryAddChild(element.Value())) {
            return false;
        }

        model = made.Value();
        canvas = element.Value();
        app.SetClock(clock.Function());
        app.SetTextContextProvider(&text);
        app.SetRoot(overlay.Value());
        const uint64 started = platform::MonotonicNanoseconds();
        if (!canvas->SetModel(model) || !Paint()) {
            return false;
        }

        printf("  %-34s        %9.3f ms\n", "open",
               Milliseconds(platform::MonotonicNanoseconds() - started));
        canvas->SetView(GraphViewTransform{});
        return Paint();
    }

    bool Paint() noexcept {
        clock.Advance(1.0 / 60.0);
        app.BeginFrame();
        return static_cast<bool>(app.SynthesizePointerMoves()) &&
               static_cast<bool>(app.UpdatePaintCache(ui::Geometry::Root(BenchViewport, {}), 1));
    }

    bool Pointer(PointerEventType type, Vec2 at) noexcept {
        ui::PointerEvent event{type, at};
        event.button = input::MouseButton::Left;
        return static_cast<bool>(app.RoutePointer(event));
    }

    // step(frame)을 Frames번 재서 쓴다.
    template <typename Step>
    bool Measure(const char* name, Step&& step) noexcept {
        Samples samples(allocator);
        for (uint32 frame = 0; frame < Frames; ++frame) {
            const uint64 started = platform::MonotonicNanoseconds();
            if (!step(frame)) {
                return false;
            }

            if (!samples.values.TryPushBack(platform::MonotonicNanoseconds() - started)) {
                return false;
            }
        }

        samples.Print(name);
        return true;
    }

    // 노드 제목 안의 패널 점이다.
    Vec2 Grab(Guid node) const noexcept {
        const Optional<Box2<float>> bounds = canvas->NodeBounds(node);
        return bounds ? canvas->View().GraphToPanel(bounds->min + Vec2{12, 6}) : Vec2{};
    }

    Allocator& allocator;
    BenchGraph graph;
    // app보다 먼저 만들어 늦게 부서진다(app이 시계 delegate와 문구 문맥 포인터를 쥔다).
    SourceTextContextProvider text;
    ui::ManualClock clock;
    SharedPtr<GraphMutatorModel> model;
    SharedPtr<GraphCanvas> canvas;
    ui::Application app;
};

bool MeasureView(Bench& bench, const char* pan, const char* hover) noexcept {
    const GraphViewTransform view = bench.canvas->View();
    const bool panned = bench.Measure(pan, [&](uint32 frame) noexcept {
        GraphViewTransform moved = view;
        moved.viewOffset += Vec2(static_cast<float>(frame % 8) * 3.0f, 2.0f);
        bench.canvas->SetView(moved);
        return bench.Paint();
    });
    bench.canvas->SetView(view);
    return panned && bench.Paint() && bench.Measure(hover, [&](uint32 frame) noexcept {
        const Vec2 at(static_cast<float>(100 + frame * 31), static_cast<float>(80 + frame * 17));
        return bench.Pointer(PointerEventType::Move, at) && bench.Paint();
    });
}

bool MeasureMarquee(Bench& bench) noexcept {
    // 노드 사이의 빈 점에서 시작한다.
    const Vec2 start{BenchNodeSpacing.x - 20, BenchNodeSpacing.y - 8};
    if (!bench.Pointer(PointerEventType::Down, start)) {
        return false;
    }

    const bool measured = bench.Measure("marquee step", [&](uint32 frame) noexcept {
        const Vec2 at =
            start + Vec2(static_cast<float>(40 + frame * 24), static_cast<float>(30 + frame * 14));
        return bench.Pointer(PointerEventType::Move, at) && bench.Paint();
    });
    return measured && bench.canvas->CancelInteraction() &&
           bench.Pointer(PointerEventType::Up, start) && bench.Paint();
}

bool MeasureDrag(Bench& bench, const char* name, uint32 count) noexcept {
    Array<Guid> nodes(bench.allocator);
    for (uint32 index = 0; index < count; ++index) {
        if (!nodes.TryPushBack(bench.graph.NodeAt(index))) {
            return false;
        }
    }

    bench.canvas->SetSelection(nodes.View());
    if (!bench.Paint()) {
        return false;
    }

    const Vec2 grab = bench.Grab(nodes[0]);
    if (!bench.Pointer(PointerEventType::Down, grab)) {
        return false;
    }

    const bool measured = bench.Measure(name, [&](uint32 frame) noexcept {
        const Vec2 at = grab + Vec2(DragStep * static_cast<float>(1 + frame % 8), DragStep);
        return bench.Pointer(PointerEventType::Move, at) && bench.Paint();
    });
    const bool cancelled = bench.canvas->CancelInteraction();
    bench.canvas->ClearSelection();
    return measured && cancelled && bench.Pointer(PointerEventType::Up, grab) && bench.Paint();
}

bool MeasureEdit(Bench& bench, const char* name, bool paint) noexcept {
    const Guid node = bench.graph.NodeAt(0);
    return bench.Measure(name, [&](uint32 frame) noexcept {
        nodegraph::GraphCommandList list(bench.allocator);
        const auto state = frame % 2 == 0 ? nodegraph::NodeEnableState::Disabled
                                          : nodegraph::NodeEnableState::Enabled;
        return list.SetEnableState(BenchGraphId, node, state) &&
               bench.model->Execute(list, Text::FromValue("Bench")).IsSuccess() &&
               (!paint || bench.Paint());
    });
}

bool MeasureSize(Allocator& allocator, uint32 nodeCount) noexcept {
    Bench bench(allocator, nodeCount);
    printf("nodes %u, wires %zu\n", nodeCount,
           bench.graph.ok ? static_cast<size_t>(bench.graph.document.graphs[0].edges.Size()) : 0);
    if (!bench.Open()) {
        return false;
    }

    const bool near =
        bench.Measure("frame without changes", [&](uint32) noexcept { return bench.Paint(); }) &&
        MeasureView(bench, "pan 1:1", "hover 1:1") && MeasureMarquee(bench) &&
        MeasureDrag(bench, "drag one node", 1) &&
        MeasureDrag(bench, "drag 100 nodes", DraggedNodes) &&
        MeasureEdit(bench, "edit one node, model only", false) && bench.Paint() &&
        MeasureEdit(bench, "edit one node, with frame", true);
    if (!near) {
        return false;
    }

    GraphViewTransform far;
    (void)far.ZoomAbout({}, FarZoomSteps, false);
    bench.canvas->SetView(far);
    return bench.Paint() && MeasureView(bench, "pan zoomed out", "hover zoomed out");
}

uint32 ParseCount(StringView text) noexcept {
    uint32 value = 0;
    for (usize index = 0; index < text.ByteCount(); ++index) {
        const char digit = text.Data()[index];
        if (digit < '0' || digit > '9') {
            return 0;
        }

        value = value * 10 + static_cast<uint32>(digit - '0');
    }

    return value;
}

// 실행 본문이다(Launch 공통 실행 계층이 크래시 수집·명령줄 캡처 뒤 부른다).
int RunMain(launch::ApplicationContext& context) noexcept {
    const Span<const StringView> arguments = context.Arguments();
    SystemAllocator allocator;
    for (usize index = 0; index + 1 < arguments.Size(); ++index) {
        if (!(arguments[index] == StringView("--nodes"))) {
            continue;
        }

        const uint32 count = ParseCount(arguments[index + 1]);
        if (count <= DraggedNodes) {
            printf("GraphViewBench needs --nodes > %u\n", DraggedNodes);
            return 1;
        }

        return MeasureSize(allocator, count) ? 0 : 2;
    }

    for (const uint32 count : BenchSizes) {
        if (!MeasureSize(allocator, count)) {
            printf("GraphViewBench failed at %u nodes\n", count);
            return 2;
        }
    }

    return 0;
}

// 무인 측정 도구다. 실패가 대화상자에서 멈추지 않게 OS·CRT 오류 대화상자를 끈다.
const launch::ApplicationDescription& Describe() noexcept {
    static constexpr launch::ApplicationDescription Description{
        .name = "GraphViewBench",
        .kind = launch::ApplicationKind::Tool,
        .settings = {.suppressSystemErrorDialogs = true},
        .run = &RunMain};
    return Description;
}

} // namespace

} // namespace rocks::graph_view_bench

ROCKS_IMPLEMENT_APPLICATION(rocks::graph_view_bench::Describe)
