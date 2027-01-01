#include "BenchGraph.h"
#include "CanvasBench.h"
#include "LiveBench.h"

#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <GraphView/GraphCanvas.h>
#include <Launch/EntryPoint.h>
#include <Localization/Text.h>
#include <stdio.h>

// 그래프 캔버스 비용 측정 도구다(Docs/Design/NodeGraph 11.4.16절 NG6f, 11.3절 성능 목표). 창 없는
// Application에 캔버스를 두고 노드 1,000·5,000·20,000개 문서에서 한 프레임 일을 잰다. 글꼴은 고정
// 폭 대역이라 글자 나누기 비용은 들지 않는다.
//
// 도는 그래프와 노드의 표시, 툴팁의 작은 그림도 잰다(11.4.16절의 표).
//
// 사용: GraphViewBench [--nodes N] [--live]
//   --nodes: 한 크기만 잰다
//   --live: 도는 그래프만 잰다(기본 2,000개)
namespace rocks::graph_view_bench {

namespace {

using editor::GraphViewTransform;
using ui::PointerEventType;

constexpr uint32 BenchSizes[] = {1000, 5000, 20000};
constexpr uint32 LiveSize = 2000;
// 여럿 끌기의 노드 수다.
constexpr uint32 DraggedNodes = 100;
constexpr float DragStep = 16;
constexpr int32 FarZoomSteps = -9;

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
    uint32 nodes = 0;
    bool isLive = false;
    for (usize index = 0; index < arguments.Size(); ++index) {
        if (arguments[index] == StringView("--live")) {
            isLive = true;
            continue;
        }

        nodes = arguments[index] == StringView("--nodes") && index + 1 < arguments.Size()
                    ? ParseCount(arguments[++index])
                    : 0;
        if (nodes <= DraggedNodes) {
            printf("usage: GraphViewBench [--nodes N] [--live], where N > %u\n", DraggedNodes);
            return 1;
        }
    }

    if (nodes != 0 && !isLive) {
        return MeasureSize(allocator, nodes) ? 0 : 2;
    }

    if (!isLive) {
        for (const uint32 count : BenchSizes) {
            if (!MeasureSize(allocator, count)) {
                printf("GraphViewBench failed at %u nodes\n", count);
                return 2;
            }
        }
    }

    if (!MeasureLive(allocator, nodes != 0 ? nodes : LiveSize)) {
        printf("GraphViewBench failed to measure a running graph\n");
        return 2;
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
