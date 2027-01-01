#include "LiveBench.h"

#include "CanvasBench.h"

#include <Base/InitializerList.h>
#include <GraphView/GraphNodeActivitySource.h>
#include <GraphView/GraphNodeMarkSource.h>
#include <GraphView/GraphNodeToolTip.h>
#include <GraphView/GraphPinPresenter.h>
#include <GraphView/GraphWireActivity.h>
#include <GraphView/GraphZoomLevels.h>
#include <Localization/Text.h>
#include <UiCore/VectorImageKey.h>

namespace rocks::graph_view_bench {

namespace {

using editor::GraphNodeActivity;
using editor::GraphNodeActivityKind;
using editor::GraphViewTransform;
using editor::GraphWireActivity;
using editor::GraphWireActivityKind;
using editor::GraphZoomLevels;

constexpr uint32 MarkCount = 20;
// 세기가 도는 단계의 수다.
constexpr uint32 LevelSteps = 32;
// 노드 넷에 하나는 돌지 않는다. 어느 것인지는 프레임마다 바뀐다.
constexpr uint32 IdleStride = 4;
// Medium 등급이고 노드 100개쯤이 보이는 배율이다("-3").
constexpr int32 CaptionZoomLevel = 9;
static_assert(GraphZoomLevels[CaptionZoomLevel].detail == editor::GraphDetail::Medium,
              "captions are measured at the medium detail");
constexpr double ToolTipDelay = 0.5;
constexpr uint32 ToolTipGraphSizes[] = {100, 500, 2000};
// 노드 사이의 빈 점이다.
constexpr Vec2 EmptyPoint{BenchNodeSpacing.x - 20, BenchNodeSpacing.y - 8};
constexpr ui::VectorImageKey MarkIcon = ui::VectorImageKey::FromPath("Common/Visible");

// 프레임마다 모든 노드의 상태가 바뀌는 그래프다.
class RunningNodes final : public editor::GraphNodeActivitySource {
public:
    GraphNodeActivity Activity(const nodegraph::GraphNode& node) const noexcept override {
        const uint64 place = node.id.low + frame;
        if (place % IdleStride == 0) {
            return {
                .kind = GraphNodeActivityKind::Idle, .level = 0.0f, .progress = {}, .caption = 0};
        }

        return {.kind = GraphNodeActivityKind::Running,
                .level = LevelOf(place),
                .progress = {},
                .caption = frame};
    }

    Result<Text> Caption(Guid node, uint32 caption) const noexcept override {
        (void)node;
        ++captions;
        char line[32];
        const int written = snprintf(line, sizeof(line), "%.3f s", caption / 60.0);
        return written > 0 ? Result<Text>::Success(
                                 Text::FromValue(StringView(line, static_cast<usize>(written))))
                           : Result<Text>::Failure(ErrorCode::InvalidArgument);
    }

    GraphWireActivity WireActivity(const nodegraph::GraphEdge& edge) const noexcept {
        const uint64 place = edge.fromNode.low + frame;
        if (place % IdleStride == 0) {
            return {.kind = GraphWireActivityKind::Idle, .level = 0.0f, .history = {}};
        }

        return {.kind = GraphWireActivityKind::Weight, .level = LevelOf(place), .history = {}};
    }

    // 1부터다. 글의 번호로도 쓴다(0은 글이 없다는 뜻이다).
    uint32 frame = 1;
    mutable uint32 captions = 0;

private:
    static float LevelOf(uint64 place) noexcept {
        return static_cast<float>(place % LevelSteps + 1) / static_cast<float>(LevelSteps);
    }
};

// 고르게 떨어진 노드 MarkCount개에 표시를 단다.
class WatchedNodes final : public editor::GraphNodeMarkSource {
public:
    explicit WatchedNodes(uint32 nodeCount) noexcept : stride(nodeCount / MarkCount) {
    }

    editor::GraphNodeMark Mark(Guid node) const noexcept override {
        if ((node.low - 1) % stride != 0 || (node.low - 1) / stride >= MarkCount) {
            return {};
        }

        return {.icon = MarkIcon,
                .color = ui::ColorRef::Specified({1.0f, 0.5f, 0.25f, 1.0f}),
                .opacity = (frame & 1) != 0 ? 1.0f : 0.5f};
    }

    void Press(Guid node) noexcept override {
        (void)node;
    }

    Text ToolTip(Guid node) const noexcept override {
        (void)node;
        return Text();
    }

    uint64 stride;
    uint32 frame = 0;
};

// 노드마다 글 한 줄과, 켜면 그래프 전체의 작은 그림을 주는 처리기다.
class ThumbnailToolTips final : public editor::GraphPinPresenter {
public:
    bool Update(const nodegraph::GraphReadView& view, Guid graph) noexcept override {
        (void)view;
        (void)graph;
        return false;
    }

    void Present(const editor::GraphPinPresentationQuery& query,
                 editor::GraphPinPresentation& out) const noexcept override {
        (void)query;
        (void)out;
    }

    bool HasNodeToolTips() const noexcept override {
        return true;
    }

    Result<bool> DescribeNodeToolTip(const nodegraph::GraphReadView& view,
                                     const nodegraph::GraphNode& node,
                                     editor::GraphNodeToolTip& out) const noexcept override {
        (void)view;
        (void)node;
        out.title = Invariant("Add");
        out.thumbnailGraph = hasPicture ? BenchGraphId : Guid{};
        return Result<bool>::Success(true);
    }

    bool hasPicture = false;
};

// 그래프 전체가 들어오는 가장 큰 배율이다. 없으면 가장 작은 배율이다.
GraphViewTransform WholeGraphView(const BenchGraph& graph, uint32 nodeCount) noexcept {
    const uint32 rows = (nodeCount + graph.columns - 1) / graph.columns;
    const Vec2 extent{static_cast<float>(graph.columns) * BenchNodeSpacing.x,
                      static_cast<float>(rows) * BenchNodeSpacing.y};
    GraphViewTransform view;
    while (view.zoomLevel > 0) {
        const float amount = GraphZoomLevels[view.zoomLevel].amount;
        if (extent.x * amount <= BenchViewport.x && extent.y * amount <= BenchViewport.y) {
            break;
        }

        --view.zoomLevel;
    }

    return view;
}

// 프레임마다 활동을 바꾸는 시간을 다시 묻는 호출만, 그리기까지의 두 가지로 잰다.
bool MeasureActivity(Bench& bench, RunningNodes& running, const char* refreshName,
                     const char* frameName) noexcept {
    const auto refresh = [&](uint32) noexcept {
        bench.canvas->RefreshNodeActivity();
        bench.canvas->RefreshWireActivity();
        return true;
    };
    const auto advance = [&](uint32) noexcept {
        ++running.frame;
        return true;
    };
    return bench.MeasureOnly(refreshName, advance, refresh,
                             [&](uint32) noexcept { return bench.Paint(); }) &&
           bench.MeasureOnly(
               frameName, advance,
               [&](uint32 frame) noexcept { return refresh(frame) && bench.Paint(); },
               [](uint32) noexcept { return true; });
}

bool MeasureCaptions(Bench& bench, RunningNodes& running) noexcept {
    GraphViewTransform near;
    near.zoomLevel = CaptionZoomLevel;
    bench.canvas->SetView(near);
    if (!bench.Paint()) {
        return false;
    }

    running.captions = 0;
    if (!MeasureActivity(bench, running, "captions, refresh only", "captions, with frame")) {
        return false;
    }

    // MeasureActivity는 Frames번씩 두 번 잰다.
    const uint32 written = running.captions / (Frames * 2);
    printf("  %-34s %u\n", "captions written per frame", written);
    return written > 0;
}

bool MeasureMarks(Bench& bench, RunningNodes& running, uint32 nodeCount) noexcept {
    auto made = SharedPtr<WatchedNodes>::TryMake(bench.allocator, nodeCount);
    if (!made) {
        return false;
    }

    const SharedPtr<WatchedNodes> watched = made.Value();
    bench.canvas->SetNodeMarkSource(SharedPtr<editor::GraphNodeMarkSource>(watched));
    if (!bench.Paint()) {
        return false;
    }

    uint32 placed = 0;
    for (uint32 mark = 0; mark < MarkCount; ++mark) {
        const Guid node = bench.graph.NodeAt(mark * static_cast<uint32>(watched->stride));
        placed += bench.canvas->NodeMarkBounds(node) ? 1 : 0;
    }

    printf("  %-34s %u\n", "marks placed", placed);
    const auto refresh = [&](uint32) noexcept {
        ++watched->frame;
        bench.canvas->RefreshNodeMarks();
        return bench.Paint();
    };
    const bool measured = placed == MarkCount && bench.Measure("marks, with frame", refresh) &&
                          MeasureActivity(bench, running, "marks and activity, refresh only",
                                          "marks and activity, with frame");
    bench.canvas->SetNodeMarkSource({});
    return measured;
}

bool MeasureRunning(Allocator& allocator, uint32 nodeCount) noexcept {
    // 캔버스가 처리기를 쥐므로 bench보다 먼저 만들어 늦게 부서진다.
    auto made = SharedPtr<RunningNodes>::TryMake(allocator);
    Bench bench(allocator, nodeCount);
    printf("running graph, nodes %u\n", nodeCount);
    if (!made || !bench.Open()) {
        return false;
    }

    const SharedPtr<RunningNodes> running = made.Value();
    const GraphViewTransform whole = WholeGraphView(bench.graph, nodeCount);
    bench.canvas->SetView(whole);
    bench.canvas->SetNodeActivitySource(SharedPtr<editor::GraphNodeActivitySource>(running));
    bench.canvas->SetWireActivitySource(editor::GraphWireActivitySource::CreateLambda(
        [running](const nodegraph::GraphEdge& edge) noexcept {
            return running->WireActivity(edge);
        }));
    return bench.Paint() &&
           MeasureActivity(bench, *running, "whole graph, refresh only",
                           "whole graph, with frame") &&
           MeasureMarks(bench, *running, nodeCount) && MeasureCaptions(bench, *running);
}

// 포인터를 빈 곳에서 노드로 옮기고 지연이 지나 툴팁이 뜨는 두 프레임을 잰다.
bool MeasureToolTip(Bench& bench, const char* name) noexcept {
    const Vec2 node = bench.Grab(bench.graph.NodeAt(0));
    const auto leaveAndHover = [&](uint32) noexcept {
        if (!bench.Pointer(ui::PointerEventType::Move, EmptyPoint) || !bench.Paint() ||
            bench.app.IsToolTipOpen(0) || !bench.Pointer(ui::PointerEventType::Move, node) ||
            !bench.Paint()) {
            return false;
        }

        bench.clock.Advance(ToolTipDelay * 2.0);
        return true;
    };
    return bench.MeasureOnly(
        name, leaveAndHover, [&](uint32) noexcept { return bench.Paint() && bench.Paint(); },
        [&](uint32) noexcept { return bench.app.IsToolTipOpen(0); });
}

bool MeasureThumbnail(Allocator& allocator, uint32 nodeCount) noexcept {
    auto made = SharedPtr<ThumbnailToolTips>::TryMake(allocator);
    Bench bench(allocator, nodeCount);
    printf("node tool tip, graph nodes %u\n", nodeCount);
    if (!made || !bench.Open() || !bench.app.SetToolTipTiming(ToolTipDelay, 0.0)) {
        return false;
    }

    const SharedPtr<ThumbnailToolTips> tips = made.Value();
    bench.canvas->SetPinPresenter(SharedPtr<editor::GraphPinPresenter>(tips));
    if (!bench.Paint() || !MeasureToolTip(bench, "open tool tip, text only")) {
        return false;
    }

    tips->hasPicture = true;
    return MeasureToolTip(bench, "open tool tip, with thumbnail");
}

} // namespace

bool MeasureLive(Allocator& allocator, uint32 nodeCount) noexcept {
    if (!MeasureRunning(allocator, nodeCount)) {
        return false;
    }

    for (const uint32 count : ToolTipGraphSizes) {
        if (!MeasureThumbnail(allocator, count)) {
            return false;
        }
    }

    return true;
}

} // namespace rocks::graph_view_bench
