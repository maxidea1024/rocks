#include "CellBench.h"
#include "InstancedMeshBench.h"
#include "NavigationBench.h"
#include "SelectionBench.h"

#include <Launch/EntryPoint.h>
#include <stdio.h>

// 월드 스트리밍 측정 도구다(Docs/Design/WorldStreaming 5장 — WS5 측정). 인자는 없다.
// - 셀 고르기: 셀 1,024개부터 65,536개까지, 소스 하나와 넷
// - 경계 왕복: 소스가 셀 경계에서 왕복할 때 바뀌는 셀 수
// - 셀 하나: Actor 10·100·1,000개 셀의 준비·편입·시작 프레임·내리기 시간
// - navigation: 묶음 크기 256·512·1,024 m 셀의 tile 붙이기·떼기 시간(Docs/Design/Navigation 8.6절)
// - 인스턴스 메시: 인스턴스 65,536개까지의 navmesh 빌드와 하나를 옮긴 Tick 시간(같은 문서 13장)
namespace {

using namespace rocks;

constexpr int ExitFailed = 1;

int RunMain(launch::ApplicationContext& context) noexcept {
    // 100이 완료 조건의 셀 1만 개다.
    constexpr uint32 Sides[] = {32, 100, 256};
    for (const uint32 side : Sides) {
        if (!streaming_bench::MeasureSelection(side)) {
            printf("StreamingBench failed: selection with %u cells per side\n", side);
            return ExitFailed;
        }
    }

    if (!streaming_bench::MeasureBoundaryRoundTrips()) {
        printf("StreamingBench failed: boundary round trips\n");
        return ExitFailed;
    }

    constexpr uint32 ActorCounts[] = {10, 100, 1000};
    for (const uint32 actors : ActorCounts) {
        if (!streaming_bench::MeasureCell(context.Modules(), actors)) {
            printf("StreamingBench failed: a cell with %u actors\n", actors);
            return ExitFailed;
        }
    }

    if (!streaming_bench::MeasureNavigation(context.Modules())) {
        printf("StreamingBench failed: navigation cells\n");
        return ExitFailed;
    }

    if (!streaming_bench::MeasureInstancedMeshes(context.Modules())) {
        printf("StreamingBench failed: instanced meshes in the navmesh\n");
        return ExitFailed;
    }

    return 0;
}

// 무인 측정 도구다. 실패가 대화상자에서 멈추지 않게 OS·CRT 오류 대화상자를 끈다.
const launch::ApplicationDescription& Describe() noexcept {
    static constexpr launch::ApplicationDescription Description{
        .name = "StreamingBench",
        .kind = launch::ApplicationKind::Tool,
        .settings = {.suppressSystemErrorDialogs = true},
        .run = &RunMain};
    return Description;
}

} // namespace

ROCKS_IMPLEMENT_APPLICATION(Describe)
