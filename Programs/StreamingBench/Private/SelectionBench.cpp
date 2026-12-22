#include "SelectionBench.h"

#include "BenchAllocator.h"

#include <Core/Containers/Array.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/Clock.h>
#include <WorldStreaming/StreamingCellIndex.h>
#include <WorldStreaming/StreamingCellSelection.h>
#include <WorldStreaming/StreamingSourceChange.h>
#include <stdio.h>

namespace streaming_bench {

namespace {

using namespace rocks;

constexpr double MicrosecondsPerNanosecond = 1.0e-3;

// 기본 격자(StreamingGrid)의 정사각형 셀 표와 그 판정이다. 표의 가운데가 원점이다.
struct SquareMap {
    SquareMap() noexcept
        : names(memory), settings(memory), index(memory), layerTargets(memory), selection(memory) {
    }

    ~SquareMap() {
        (void)names.Shutdown();
    }

    bool Build(uint32 sideCells) noexcept {
        if (!names.Initialize()) {
            return false;
        }

        auto main = names.TryIntern(DefaultStreamingGridName);
        if (!main) {
            return false;
        }

        const double edge = settings.mainGrid.cellSize;
        const double start = -0.5 * edge * sideCells;
        Array<StreamingCellInfo> cells(memory);
        for (uint32 number = 0; number < sideCells * sideCells; ++number) {
            StreamingCellInfo cell(memory);
            auto name = TryFormat(memory, "Cell_{}", number);
            if (!name) {
                return false;
            }

            cell.name = Move(name.Value());
            const Vec3d low(start + edge * (number % sideCells),
                            start + edge * (number / sideCells), 0.0);
            cell.cellBounds = Box<double>(low, Vec3d(low.x + edge, low.y + edge, edge));
            cell.contentBounds = cell.cellBounds;
            if (!cells.TryPushBack(Move(cell)) ||
                !layerTargets.TryPushBack(StreamingCellTarget::Activated)) {
                return false;
            }
        }

        const uint64 started = platform::MonotonicNanoseconds();
        const bool built = index.Build(settings, main.Value(), Move(cells)).IsOk();
        buildNanoseconds = platform::MonotonicNanoseconds() - started;
        return built;
    }

    BenchAllocator memory;
    NamePool names;
    WorldStreamingSettings settings;
    StreamingCellIndex index;
    Array<StreamingCellTarget> layerTargets;
    StreamingCellSelection selection;
    uint64 buildNanoseconds = 0;
};

} // namespace

bool MeasureSelection(uint32 sideCells) noexcept {
    constexpr uint32 Rounds = 2000;
    constexpr uint32 SourceCounts[] = {1, 4};
    // 판정마다 소스가 이만큼 움직인다. 건너뛰기 문턱보다 길어 늘 새로 고르는 경우다.
    constexpr double Step = 2.0 * StreamingSourceMoveThreshold;
    // 소스끼리 떨어진 거리다. 로드 범위가 일부 겹친다.
    constexpr double Spread = 20000.0;
    SquareMap map;
    if (!map.Build(sideCells)) {
        return false;
    }

    printf("selection cells=%u indexBuild=%.2fms\n", sideCells * sideCells,
           static_cast<double>(map.buildNanoseconds) * 1.0e-6);
    // 소스는 표의 가운데 절반을 되풀이해 지난다. 표 밖으로 나가면 고를 셀이 없어 빨라 보인다.
    const double travel = 0.5 * map.settings.mainGrid.cellSize * sideCells;
    const uint32 stepsAcross = static_cast<uint32>(travel / Step);
    for (const uint32 count : SourceCounts) {
        Array<StreamingSource> sources(map.memory);
        for (uint32 number = 0; number < count; ++number) {
            StreamingSource source(map.memory);
            source.location = Vec3d(0.0, Spread * number, 0.0);
            if (!sources.TryPushBack(Move(source))) {
                return false;
            }
        }

        uint64 total = 0;
        uint64 longest = 0;
        uint64 selected = 0;
        for (uint32 round = 0; round < Rounds; ++round) {
            for (StreamingSource& source : sources) {
                source.location.x = -0.5 * travel + Step * (round % stepsAcross);
            }

            const uint64 started = platform::MonotonicNanoseconds();
            const bool ran =
                map.selection.Select(map.index, sources.View(), map.layerTargets.View()).IsOk();
            const uint64 spent = platform::MonotonicNanoseconds() - started;
            if (!ran) {
                return false;
            }

            total += spent;
            longest = spent > longest ? spent : longest;
            selected += map.selection.Order().Size();
        }

        printf("  sources=%u average=%.2fus longest=%.2fus selectedCells=%.1f\n", count,
               static_cast<double>(total) * MicrosecondsPerNanosecond / Rounds,
               static_cast<double>(longest) * MicrosecondsPerNanosecond,
               static_cast<double>(selected) / Rounds);
    }

    return true;
}

bool MeasureBoundaryRoundTrips() noexcept {
    constexpr uint32 SideCells = 16;
    constexpr uint32 RoundTrips = 100;
    // 한 프레임에 움직이는 거리다(60 Hz에서 6 m/s — 기본 걷기 속도).
    constexpr double FrameStep = 10.0;
    constexpr double Amplitudes[] = {100.0, 200.0, 400.0, 800.0, 1600.0, 6400.0};
    SquareMap map;
    if (!map.Build(SideCells)) {
        return false;
    }

    // 로드 범위 끝이 셀 경계에 걸리는 자리에서 왕복해야 셀이 드나든다. 기본값은 로드 범위가 셀
    // 한 변의 배수라 소스가 경계에 있으면 그렇다.
    printf("boundary round trips cellSize=%d loadingRange=%d\n", map.settings.mainGrid.cellSize,
           map.settings.mainGrid.loadingRange);
    for (const double amplitude : Amplitudes) {
        Array<StreamingSource> used(map.memory);
        Array<StreamingSource> now(map.memory);
        Array<StreamingCellTarget> before(map.memory);
        if (!used.TryPushBack(StreamingSource(map.memory)) ||
            !now.TryPushBack(StreamingSource(map.memory)) ||
            !map.selection.Select(map.index, now.View(), map.layerTargets.View())) {
            return false;
        }

        for (const StreamingCellDemand& demand : map.selection.Demands()) {
            if (!before.TryPushBack(demand.target)) {
                return false;
            }
        }

        const uint32 framesPerSide = static_cast<uint32>(amplitude / FrameStep);
        uint64 selections = 0;
        uint64 changes = 0;
        for (uint32 frame = 0; frame < RoundTrips * framesPerSide * 4; ++frame) {
            // 0 → +진폭 → 0 → -진폭 → 0을 되풀이한다.
            const uint32 phase = (frame / framesPerSide) % 4;
            const double direction = phase == 0 || phase == 3 ? 1.0 : -1.0;
            now[0].location.x += direction * FrameStep;
            if (MatchesStreamingSources(used.View(), now.View())) {
                continue;
            }

            if (!map.selection.Select(map.index, now.View(), map.layerTargets.View())) {
                return false;
            }

            used[0].location = now[0].location;
            ++selections;
            const Span<const StreamingCellDemand> demands = map.selection.Demands();
            for (usize cell = 0; cell < demands.Size(); ++cell) {
                changes += demands[cell].target != before[cell] ? 1u : 0u;
                before[cell] = demands[cell].target;
            }
        }

        printf("  amplitude=%.0fcm selectionsPerTrip=%.2f cellChangesPerTrip=%.2f\n", amplitude,
               static_cast<double>(selections) / RoundTrips,
               static_cast<double>(changes) / RoundTrips);
    }

    return true;
}

} // namespace streaming_bench
