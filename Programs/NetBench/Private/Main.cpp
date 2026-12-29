#include <Core/Algorithms.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/NumberText.h>
#include <Launch/EntryPoint.h>
#include <ModuleLoader/ModuleLoader.h>
#include <NetLoad/NetLoadRun.h>
#include <stdio.h>

// 네트워킹 부하 측정 도구다(Docs/Design/GameNetworking 7.34절). 장면마다 여러 번 돌려 가운데 값을
// 낸다. 같은 seed의 실행끼리 봇이 받은 평문이 다르면 결과를 내지 않고 실패한다.
//
// 사용: NetBench [--scene steady|burst|busy|crowd]... [--runs N] [--json] [--connections N]
//   [--actors N] [--movers N] [--neighbors N] [--burst N] [--crowd N] [--crowd-movers N]
//   [--tick-rate N] [--warm N] [--ticks N] [--send-rate N] [--seed N] [--set <CVar>=<값>]...
// --scene이 없으면 넷을 모두 돌린다. --json은 표 대신 장면마다 한 줄을 쓴다.
namespace {

using namespace rocks;
using namespace rocks::net;

constexpr int ExitUsage = 2;
constexpr int ExitFailed = 1;
constexpr double BytesPerMebibyte = 1024.0 * 1024.0;
constexpr double NsPerMillisecond = 1e6;
constexpr usize MaxSettings = 32;
constexpr uint32 MaxRuns = 32;

// steady의 합격선이다.
constexpr double PassNetworkMs = 4.0;
constexpr double PassMemoryMiB = 150.0;

constexpr const char* StageNames[] = {
    "receive.socket", "receive.process", "send.prepare", "send.capture", "send.judge",
    "send.apply",     "send.share",      "send.write",   "send.flush",   "send.finish",
};
static_assert(sizeof(StageNames) / sizeof(StageNames[0]) == NetStageCount);

struct BenchOptions {
    NetLoadDesc load;
    bool scenes[NetLoadSceneCount] = {};
    bool isJson = false;
    uint32 runs = 3;
    NetLoadSetting settings[MaxSettings];
    usize settingCount = 0;
};

// 한 번 돌린 결과다. 여러 번의 가운데 값도 같은 모양이다.
struct BenchResult {
    NetLoadSpread network;
    NetLoadSpread frame;
    NetLoadSpread longest;
    NetLoadSpread stages[NetStageCount];
    NetLoadSpread allocations;
    double totalMiB = 0.0;
    double storeMiB = 0.0;
    double connectionMiB = 0.0;
    double bytesPerSecond = 0.0; // 연결 하나의 평균
    double meanScope = 0.0;
    double starved = 0.0;
    double pending = 0.0;
    double overruns = 0.0; // 네트워크만으로 한 tick을 넘긴 tick의 수
};

constexpr usize ResultValues = sizeof(BenchResult) / sizeof(double);
static_assert(sizeof(BenchResult) == ResultValues * sizeof(double));

template <class Read>
NetLoadSpread SpreadOver(const NetLoadReport& report, Span<double> scratch, Read&& read) noexcept {
    for (usize index = 0; index < scratch.Size(); ++index) {
        scratch[index] = read(report.ticks[index]);
    }

    return SpreadOf(scratch);
}

Result<BenchResult> Reduce(Allocator& allocator, const NetLoadDesc& desc,
                           const NetLoadReport& report) noexcept {
    Array<double> values(allocator);
    if (auto sized = values.TryResize(report.ticks.Size()); !sized) {
        return Result<BenchResult>::Failure(sized.Error());
    }

    const Span<double> scratch = values.View();
    BenchResult result;
    result.network = SpreadOver(report, scratch, [](const NetLoadTick& tick) noexcept {
        return static_cast<double>(tick.network.TotalNs()) / NsPerMillisecond;
    });
    result.frame = SpreadOver(report, scratch, [](const NetLoadTick& tick) noexcept {
        return static_cast<double>(tick.frameNs) / NsPerMillisecond;
    });
    result.longest = SpreadOver(report, scratch, [](const NetLoadTick& tick) noexcept {
        return static_cast<double>(tick.network.longestConnectionNs) / NsPerMillisecond;
    });
    result.allocations = SpreadOver(report, scratch, [](const NetLoadTick& tick) noexcept {
        return static_cast<double>(tick.network.allocations);
    });
    for (usize stage = 0; stage < NetStageCount; ++stage) {
        result.stages[stage] = SpreadOver(report, scratch, [&](const NetLoadTick& tick) noexcept {
            return static_cast<double>(tick.network.elapsedNs[stage]) / NsPerMillisecond;
        });
    }

    const double tickMs = 1000.0 / desc.tickRate;
    for (const NetLoadTick& tick : report.ticks) {
        result.overruns +=
            static_cast<double>(tick.network.TotalNs()) / NsPerMillisecond > tickMs ? 1.0 : 0.0;
    }

    const double seconds = static_cast<double>(desc.ticks) / desc.tickRate;
    result.totalMiB = static_cast<double>(report.totalBytes) / BytesPerMebibyte;
    result.storeMiB = static_cast<double>(report.storeBytes) / BytesPerMebibyte;
    result.connectionMiB = static_cast<double>(report.connectionBytes) / BytesPerMebibyte;
    result.bytesPerSecond =
        static_cast<double>(report.sentBytes) / seconds / static_cast<double>(desc.connections);
    result.meanScope = report.meanScope;
    result.starved = report.mostStarved;
    result.pending = report.mostPending;
    return Result<BenchResult>::Success(result);
}

// 값마다 따로 가운데를 고른다. 짝수면 큰 쪽이다.
BenchResult MedianOf(Span<const BenchResult> results) noexcept {
    BenchResult median;
    double* target = reinterpret_cast<double*>(&median);
    for (usize value = 0; value < ResultValues; ++value) {
        double sorted[MaxRuns];
        for (usize run = 0; run < results.Size(); ++run) {
            sorted[run] = reinterpret_cast<const double*>(&results[run])[value];
        }

        algo::Sort(Span<double>(sorted, results.Size()));
        target[value] = sorted[results.Size() / 2];
    }

    return median;
}

void PrintRow(const char* name, const NetLoadSpread& spread) noexcept {
    printf("  %-22s %9.3f %9.3f %9.3f %9.3f\n", name, spread.mean, spread.median, spread.p99,
           spread.most);
}

void PrintTable(const BenchOptions& options, const BenchResult& result, uint64 hash) noexcept {
    const NetLoadDesc& load = options.load;
    const StringView scene = NetLoadSceneName(load.scene);
    printf("%.*s: %u connections, %u actors, %u movers, %u Hz, %u ticks, median of %u runs\n",
           static_cast<int>(scene.ByteCount()), scene.Data(), load.connections, load.actors,
           load.movers, load.tickRate, load.ticks, options.runs);
    printf("  %-22s %9s %9s %9s %9s\n", "ms per tick", "mean", "median", "p99", "max");
    PrintRow("network", result.network);
    for (usize stage = 0; stage < NetStageCount; ++stage) {
        PrintRow(StageNames[stage], result.stages[stage]);
    }

    PrintRow("longest connection", result.longest);
    PrintRow("engine frame", result.frame);
    PrintRow("allocations (count)", result.allocations);
    printf("  memory %.1f MiB (store %.1f, connections %.1f)\n", result.totalMiB, result.storeMiB,
           result.connectionMiB);
    printf("  sent %.0f byte/s per connection, scope %.0f, starved %.0f, pending %.0f, "
           "ticks over the tick length %.0f\n",
           result.bytesPerSecond, result.meanScope, result.starved, result.pending,
           result.overruns);
    printf("  plaintext hash %016llx\n", static_cast<unsigned long long>(hash));
    if (load.scene == NetLoadScene::Steady) {
        const bool isPassed = result.network.p99 <= PassNetworkMs && result.overruns == 0.0 &&
                              result.starved == 0.0 && result.totalMiB <= PassMemoryMiB &&
                              result.allocations.most == 0.0;
        printf("  goal (p99 <= %.0f ms, no overrun, none starved, <= %.0f MiB, no allocation): "
               "%s\n",
               PassNetworkMs, PassMemoryMiB, isPassed ? "met" : "not met");
    }
}

void PrintSpread(const char* name, const NetLoadSpread& spread) noexcept {
    printf(",\"%s\":{\"mean\":%.6f,\"median\":%.6f,\"p99\":%.6f,\"max\":%.6f}", name, spread.mean,
           spread.median, spread.p99, spread.most);
}

void PrintJson(const BenchOptions& options, const BenchResult& result, uint64 hash) noexcept {
    const NetLoadDesc& load = options.load;
    const StringView scene = NetLoadSceneName(load.scene);
    printf("{\"scene\":\"%.*s\",\"connections\":%u,\"actors\":%u,\"movers\":%u,\"neighbors\":%u,"
           "\"tickRate\":%u,\"ticks\":%u,\"sendRate\":%u,\"seed\":%llu,\"runs\":%u,"
           "\"plaintextHash\":\"%016llx\"",
           static_cast<int>(scene.ByteCount()), scene.Data(), load.connections, load.actors,
           load.movers, load.neighbors, load.tickRate, load.ticks, load.sendRate,
           static_cast<unsigned long long>(load.seed), options.runs,
           static_cast<unsigned long long>(hash));
    PrintSpread("network_ms", result.network);
    for (usize stage = 0; stage < NetStageCount; ++stage) {
        char name[64];
        (void)snprintf(name, sizeof(name), "%s.ms", StageNames[stage]);
        PrintSpread(name, result.stages[stage]);
    }

    PrintSpread("longest_connection_ms", result.longest);
    PrintSpread("frame_ms", result.frame);
    PrintSpread("allocations", result.allocations);
    printf(",\"totalMiB\":%.3f,\"storeMiB\":%.3f,\"connectionMiB\":%.3f,"
           "\"bytesPerSecondPerConnection\":%.1f,\"meanScope\":%.1f,\"starved\":%.0f,"
           "\"pending\":%.0f,\"overruns\":%.0f}\n",
           result.totalMiB, result.storeMiB, result.connectionMiB, result.bytesPerSecond,
           result.meanScope, result.starved, result.pending, result.overruns);
}

bool RunScene(ModuleLoader& modules, const BenchOptions& options) noexcept {
    SystemAllocator allocator;
    BenchResult results[MaxRuns];
    uint64 hash = 0;
    for (uint32 run = 0; run < options.runs; ++run) {
        NetLoadReport report;
        if (auto ran = RunNetLoad(modules, options.load, report); !ran) {
            printf("NetBench failed: %s\n", ErrorCodeName(ran.Error()));
            return false;
        }

        if (run != 0 && report.plaintextHash != hash) {
            printf("NetBench failed: two runs with the same seed sent different bytes\n");
            return false;
        }

        hash = report.plaintextHash;
        auto reduced = Reduce(allocator, options.load, report);
        if (!reduced) {
            printf("NetBench failed: %s\n", ErrorCodeName(reduced.Error()));
            return false;
        }

        results[run] = reduced.Value();
    }

    const BenchResult median = MedianOf(Span<const BenchResult>(results, options.runs));
    if (options.isJson) {
        PrintJson(options, median, hash);
    } else {
        PrintTable(options, median, hash);
    }

    fflush(stdout);
    return true;
}

bool ParseScene(StringView text, BenchOptions& options) noexcept {
    for (usize scene = 0; scene < NetLoadSceneCount; ++scene) {
        if (NetLoadSceneName(static_cast<NetLoadScene>(scene)) == text) {
            options.scenes[scene] = true;
            return true;
        }
    }

    return false;
}

bool ParseSetting(StringView text, BenchOptions& options) noexcept {
    const usize split = text.Find("=");
    if (split == StringView::NotFound || split == 0 || options.settingCount == MaxSettings) {
        return false;
    }

    options.settings[options.settingCount++] = {
        text.SliceBytes(0, split), text.SliceBytes(split + 1, text.ByteCount() - split - 1)};
    return true;
}

bool Parse(Span<const StringView> arguments, BenchOptions& options) noexcept {
    NetLoadDesc& load = options.load;
    const struct {
        StringView name;
        uint32* value;
    } numbers[] = {
        {"--runs", &options.runs},        {"--connections", &load.connections},
        {"--actors", &load.actors},       {"--movers", &load.movers},
        {"--neighbors", &load.neighbors}, {"--burst", &load.burstActors},
        {"--crowd", &load.crowdActors},   {"--crowd-movers", &load.crowdMovers},
        {"--tick-rate", &load.tickRate},  {"--warm", &load.warmTicks},
        {"--ticks", &load.ticks},         {"--send-rate", &load.sendRate},
    };
    for (usize index = 0; index < arguments.Size(); ++index) {
        const StringView name = arguments[index];
        if (name == StringView("--json")) {
            options.isJson = true;
            continue;
        }

        if (++index == arguments.Size()) {
            return false;
        }

        const StringView value = arguments[index];
        bool isRead = false;
        if (name == StringView("--scene")) {
            isRead = ParseScene(value, options);
        } else if (name == StringView("--set")) {
            isRead = ParseSetting(value, options);
        } else if (name == StringView("--seed")) {
            auto seed = TryParseUInt64(value);
            isRead = seed.IsOk();
            load.seed = isRead ? seed.Value() : 0;
        } else {
            for (const auto& number : numbers) {
                if (number.name == name) {
                    auto parsed = TryParseUInt32(value);
                    isRead = parsed.IsOk();
                    *number.value = isRead ? parsed.Value() : 0;
                }
            }
        }

        if (!isRead) {
            return false;
        }
    }

    return options.runs != 0 && options.runs <= MaxRuns;
}

int RunMain(launch::ApplicationContext& context) noexcept {
    BenchOptions options;
    if (!Parse(context.Arguments(), options)) {
        printf("NetBench: wrong arguments, see Programs/NetBench/Private/Main.cpp\n");
        return ExitUsage;
    }

    options.load.settings = Span<const NetLoadSetting>(options.settings, options.settingCount);
    bool hasScene = false;
    for (const bool isChosen : options.scenes) {
        hasScene = hasScene || isChosen;
    }

    for (usize scene = 0; scene < NetLoadSceneCount; ++scene) {
        if (hasScene && !options.scenes[scene]) {
            continue;
        }

        options.load.scene = static_cast<NetLoadScene>(scene);
        if (!RunScene(context.Modules(), options)) {
            return ExitFailed;
        }
    }

    return 0;
}

// 무인 측정 도구다. 실패가 대화상자에서 멈추지 않게 OS·CRT 오류 대화상자를 끈다.
const launch::ApplicationDescription& Describe() noexcept {
    static constexpr launch::ApplicationDescription Description{
        .name = "NetBench",
        .kind = launch::ApplicationKind::Tool,
        .settings = {.suppressSystemErrorDialogs = true},
        .run = &RunMain};
    return Description;
}

} // namespace

ROCKS_IMPLEMENT_APPLICATION(Describe)
