#include "BenchDocument.h"

#include <AnimationGraph/AnimationNodeRegistry.h>
#include <AnimationGraphTools/AnimationGraphSourceMap.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/NamePool.h>
#include <Launch/EntryPoint.h>
#include <Platform/Clock.h>
#include <stdio.h>

// 애니메이션 그래프의 컴파일 비용 측정 도구다(Docs/Design/AnimationGraph 21.4절). 편집기가 편집마다
// 하는 일인 CompileAnimationGraph를 소스 맵까지 잰다. 문서는 섞기 나무와 상태 기계 둘이다.
//
// 사용: AnimationGraphBench [--nodes N]
//   --nodes: 노드의 상한. 없으면 100, 500, 2,000개를 잰다
namespace rocks::animation_graph_bench {

namespace {

constexpr uint32 BenchNodeCounts[] = {100, 500, 2000};
// 상태 기계가 서로 다른 두 상태로 나가려면 있어야 하는 수다.
constexpr uint32 LeastNodes = 60;
constexpr uint32 MostNodes = 20000;
constexpr uint32 Rounds = 21;
constexpr double NanosecondsToMilliseconds = 1e-6;

enum class Shape : uint8 {
    BlendTree,
    StateMachine
};

// times를 작은 것부터 늘어놓는다.
void Sort(uint64 (&times)[Rounds]) noexcept {
    for (uint32 index = 1; index < Rounds; ++index) {
        const uint64 time = times[index];
        uint32 at = index;
        for (; at > 0 && times[at - 1] > time; --at) {
            times[at] = times[at - 1];
        }

        times[at] = time;
    }
}

void PrintDiagnostics(const nodegraph::GraphDiagnosticList& diagnostics) noexcept {
    for (const nodegraph::GraphDiagnostic& diagnostic : diagnostics.items) {
        const StringView text = diagnostic.message.View();
        printf("  %.*s\n", static_cast<int>(text.ByteCount()), text.Data());
    }
}

bool Measure(Allocator& allocator, AnimationDocumentNodeRegistry& nodes, Shape shape,
             uint32 nodeCount) noexcept {
    const char* const name = shape == Shape::BlendTree ? "blend tree" : "state machine";
    BenchDocument document(allocator, nodes);
    const bool isBuilt = shape == Shape::BlendTree ? document.BuildBlendTree(nodeCount)
                                                   : document.BuildStateMachine(nodeCount);
    if (!isBuilt) {
        printf("The %s of %u nodes could not be built\n", name, nodeCount);
        return false;
    }

    const AnimationGraphCompileInput input = document.Input();
    nodegraph::GraphDiagnosticList diagnostics(allocator);
    Array<uint8> program(allocator);
    AnimationGraphSourceMap sourceMap(allocator);
    uint64 times[Rounds];
    for (uint64& time : times) {
        const uint64 started = platform::MonotonicNanoseconds();
        const auto compiled =
            CompileAnimationGraph(input, allocator, diagnostics, program, &sourceMap);
        time = platform::MonotonicNanoseconds() - started;
        // 경고가 있는 문서는 잴 문서가 아니다.
        if (!compiled || !diagnostics.items.IsEmpty()) {
            printf("The %s of %u nodes did not compile cleanly\n", name, nodeCount);
            PrintDiagnostics(diagnostics);
            return false;
        }
    }

    Sort(times);
    printf("%-13s nodes %5u, graphs %4u, program %7zu bytes: median %8.3f ms, best %8.3f ms, "
           "worst %8.3f ms\n",
           name, document.NodeCount(), document.GraphCount(), static_cast<size_t>(program.Size()),
           static_cast<double>(times[Rounds / 2]) * NanosecondsToMilliseconds,
           static_cast<double>(times[0]) * NanosecondsToMilliseconds,
           static_cast<double>(times[Rounds - 1]) * NanosecondsToMilliseconds);
    fflush(stdout);
    return true;
}

bool MeasureBoth(Allocator& allocator, AnimationDocumentNodeRegistry& nodes,
                 uint32 nodeCount) noexcept {
    return Measure(allocator, nodes, Shape::BlendTree, nodeCount) &&
           Measure(allocator, nodes, Shape::StateMachine, nodeCount);
}

// text를 LeastNodes에서 MostNodes까지의 10진수로 읽는다. 아니면 0이다.
uint32 ParseNodeCount(StringView text) noexcept {
    uint32 value = 0;
    for (const char digit : text) {
        if (digit < '0' || digit > '9' || value > MostNodes) {
            return 0;
        }

        value = value * 10 + static_cast<uint32>(digit - '0');
    }

    return value >= LeastNodes && value <= MostNodes ? value : 0;
}

// 실행 본문이다(Launch 공통 실행 계층이 크래시 수집·명령줄 캡처 뒤 부른다).
int RunMain(launch::ApplicationContext& context) noexcept {
    const Span<const StringView> arguments = context.Arguments();
    uint32 nodeCount = 0;
    if (arguments.Size() == 2 && arguments[0] == StringView("--nodes")) {
        nodeCount = ParseNodeCount(arguments[1]);
    }

    if (!arguments.IsEmpty() && nodeCount == 0) {
        printf("usage: AnimationGraphBench [--nodes %u-%u]\n", LeastNodes, MostNodes);
        return 1;
    }

    SystemAllocator allocator;
    NamePool names(allocator);
    AnimationNodeRegistry types(allocator);
    AnimationDocumentNodeRegistry nodes(allocator, names, types);
    if (!names.Initialize() || !RegisterBuiltInAnimationNodes(types) || !nodes.Update()) {
        printf("AnimationGraphBench could not prepare the animation nodes\n");
        return 2;
    }

    if (nodeCount != 0) {
        return MeasureBoth(allocator, nodes, nodeCount) ? 0 : 2;
    }

    for (const uint32 count : BenchNodeCounts) {
        if (!MeasureBoth(allocator, nodes, count)) {
            return 2;
        }
    }

    return 0;
}

// 무인 측정 도구다. 실패가 대화상자에서 멈추지 않게 OS·CRT 오류 대화상자를 끈다.
const launch::ApplicationDescription& Describe() noexcept {
    static constexpr launch::ApplicationDescription Description{
        .name = "AnimationGraphBench",
        .kind = launch::ApplicationKind::Tool,
        .settings = {.suppressSystemErrorDialogs = true},
        .run = &RunMain};
    return Description;
}

} // namespace

} // namespace rocks::animation_graph_bench

ROCKS_IMPLEMENT_APPLICATION(rocks::animation_graph_bench::Describe)
