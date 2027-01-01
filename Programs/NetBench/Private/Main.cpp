#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/NumberText.h>
#include <Launch/EntryPoint.h>
#include <ModuleLoader/ModuleLoader.h>
#include <NetLoad/NetLoadSummary.h>
#include <stdio.h>

// 네트워킹 부하 측정 도구다(Docs/Design/GameNetworking 7.34절). 장면마다 여러 번 돌려 가운데 값을
// 낸다. 같은 seed의 실행끼리 봇이 받은 평문이 다르면 결과를 내지 않고 실패한다.
//
// 사용: NetBench [--scene steady|burst|busy|crowd|mixed|upstream]... [--runs N] [--json]
//   [--connections N] [--actors N] [--movers N] [--neighbors N] [--map-side <cm>] [--burst N]
//   [--burst-level N] [--crowd N] [--crowd-movers N] [--tick-rate N] [--warm N] [--ticks N]
//   [--send-rate N] [--seed N]
//   [--set <CVar>=<값>]...
// --scene이 없으면 모두 돌린다. --json은 표 대신 장면마다 한 줄을 쓴다.
namespace {

using namespace rocks;
using namespace rocks::net;

constexpr int ExitUsage = 2;
constexpr int ExitFailed = 1;
constexpr usize MaxSettings = 32;

constexpr const char* BuildName = ROCKS_BUILD_DEBUG         ? "debug"
                                  : ROCKS_BUILD_DEVELOPMENT ? "development"
                                                            : "release";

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

const char* GoalName(const NetLoadDesc& load, const NetLoadSummary& result) noexcept {
    if (load.scene != NetLoadScene::Steady) {
        return "none";
    }

    switch (JudgeSteady(result)) {
    case NetLoadGoal::Met:
        return "met";
    case NetLoadGoal::NotMet:
        return "not met";
    case NetLoadGoal::NotMeasured:
        return "not measured";
    }

    return "unknown";
}

void PrintRow(const char* name, const NetLoadSpread& spread) noexcept {
    printf("  %-22s %9.3f %9.3f %9.3f %9.3f\n", name, spread.mean, spread.median, spread.p99,
           spread.most);
}

void PrintTable(const BenchOptions& options, const NetLoadSummary& result,
                const NetLoadTotals& totals) noexcept {
    const NetLoadDesc& load = options.load;
    const StringView scene = NetLoadSceneName(load.scene);
    printf("%.*s (%s): %u connections, %u actors, %u movers, map side %.0f m, %u Hz, %u ticks, "
           "median of %u runs\n",
           static_cast<int>(scene.ByteCount()), scene.Data(), BuildName, load.connections,
           load.actors, load.movers, totals.mapSide / 100.0, load.tickRate, load.ticks,
           options.runs);
    printf("  %-22s %9s %9s %9s %9s\n", "ms per tick", "mean", "median", "p99", "max");
    PrintRow("network", result.network);
    for (usize stage = 0; stage < NetStageCount; ++stage) {
        PrintRow(StageNames[stage], result.stages[stage]);
    }

    PrintRow("longest connection", result.longest);
    PrintRow("whole frame", result.frame);
    printf("  memory %.1f MiB: states %.1f, object tables %.1f, connection tables %.1f\n",
           result.totalMiB, result.storeMiB, result.objectMiB, result.connectionMiB);
    printf("  per connection: %.0f byte/s, %.0f objects, at most %.0f waiting to be sent\n",
           result.bytesPerSecond, result.meanScope, result.pending);
    const NetLoadFaults& faults = result.faults;
    printf("  worst run: %.0f allocations, %.0f starved, ticks too long %.0f (network alone "
           "%.0f)\n",
           faults.allocations, faults.starved, faults.frameOverruns, faults.networkOverruns);
    printf("  last run: %llu fields quantized, %llu of them by jobs, at most %u threads, %llu "
           "repaired\n",
           static_cast<unsigned long long>(totals.fieldsQuantized),
           static_cast<unsigned long long>(totals.fieldsShared), totals.mostWorkers,
           static_cast<unsigned long long>(totals.repairedRuns));
    printf(
        "  last run: %llu RPCs sent to players, %llu received from them, %llu of those executed\n",
        static_cast<unsigned long long>(totals.rpcsEnqueued),
        static_cast<unsigned long long>(totals.rpcsReceived),
        static_cast<unsigned long long>(totals.rpcsExecuted));
    printf("  plaintext hash %016llx, %llu judgements deferred\n",
           static_cast<unsigned long long>(totals.plaintextHash),
           static_cast<unsigned long long>(totals.deferredJudgements));
    if (load.scene == NetLoadScene::Steady) {
        printf("  goal (network p99 <= %.0f ms, memory <= %.0f MiB, none of the worst): %s\n",
               NetLoadGoalMs, NetLoadGoalMiB, GoalName(load, result));
    }
}

void PrintSpread(const char* name, const NetLoadSpread& spread) noexcept {
    printf(",\"%s\":{\"mean\":%.6f,\"median\":%.6f,\"p99\":%.6f,\"max\":%.6f}", name, spread.mean,
           spread.median, spread.p99, spread.most);
}

void PrintText(StringView text) noexcept {
    printf("\"");
    for (const char letter : text) {
        printf(letter == '"' || letter == '\\' ? "\\%c" : "%c", letter);
    }

    printf("\"");
}

void PrintJson(const BenchOptions& options, const NetLoadSummary& result,
               const NetLoadTotals& totals) noexcept {
    const NetLoadDesc& load = options.load;
    printf("{\"scene\":");
    PrintText(NetLoadSceneName(load.scene));
    printf(",\"build\":\"%s\",\"connections\":%u,\"actors\":%u,\"movers\":%u,\"neighbors\":%u,"
           "\"mapSideCm\":%.0f,\"burstActors\":%u,\"burstLevelActors\":%u,\"crowdActors\":%u,"
           "\"crowdMovers\":%u,"
           "\"tickRate\":%u,\"warmTicks\":%u,\"ticks\":%u,\"sendRate\":%u,\"seed\":%llu,"
           "\"runs\":%u,\"settings\":{",
           BuildName, load.connections, load.actors, load.movers, load.neighbors, totals.mapSide,
           load.burstActors, load.burstLevelActors, load.crowdActors, load.crowdMovers,
           load.tickRate, load.warmTicks, load.ticks, load.sendRate,
           static_cast<unsigned long long>(load.seed), options.runs);
    for (usize index = 0; index < options.settingCount; ++index) {
        printf(index == 0 ? "" : ",");
        PrintText(options.settings[index].name);
        printf(":");
        PrintText(options.settings[index].value);
    }

    printf("},\"plaintextHash\":\"%016llx\",\"deferredJudgements\":%llu",
           static_cast<unsigned long long>(totals.plaintextHash),
           static_cast<unsigned long long>(totals.deferredJudgements));
    PrintSpread("network_ms", result.network);
    for (usize stage = 0; stage < NetStageCount; ++stage) {
        char name[64];
        (void)snprintf(name, sizeof(name), "%s.ms", StageNames[stage]);
        PrintSpread(name, result.stages[stage]);
    }

    PrintSpread("longest_connection_ms", result.longest);
    PrintSpread("frame_ms", result.frame);
    const NetLoadFaults& faults = result.faults;
    printf(",\"totalMiB\":%.3f,\"storeMiB\":%.3f,\"objectMiB\":%.3f,\"connectionMiB\":%.3f,"
           "\"bytesPerSecondPerConnection\":%.1f,\"meanScope\":%.1f,\"pending\":%.0f,"
           "\"allocations\":%.0f,\"starved\":%.0f,\"overruns\":%.0f,\"networkOverruns\":%.0f,"
           "\"fieldsQuantized\":%llu,\"fieldsShared\":%llu,\"workers\":%u,\"repaired\":%llu,"
           "\"rpcsEnqueued\":%llu,\"rpcsReceived\":%llu,\"rpcsExecuted\":%llu,\"goal\":\"%s\"}\n",
           result.totalMiB, result.storeMiB, result.objectMiB, result.connectionMiB,
           result.bytesPerSecond, result.meanScope, result.pending, faults.allocations,
           faults.starved, faults.frameOverruns, faults.networkOverruns,
           static_cast<unsigned long long>(totals.fieldsQuantized),
           static_cast<unsigned long long>(totals.fieldsShared), totals.mostWorkers,
           static_cast<unsigned long long>(totals.repairedRuns),
           static_cast<unsigned long long>(totals.rpcsEnqueued),
           static_cast<unsigned long long>(totals.rpcsReceived),
           static_cast<unsigned long long>(totals.rpcsExecuted), GoalName(load, result));
}

bool RunScene(ModuleLoader& modules, const BenchOptions& options) noexcept {
    SystemAllocator allocator;
    NetLoadReport report(allocator);
    NetLoadSummary runs[NetLoadMaxRuns];
    uint64 hash = 0;
    for (uint32 run = 0; run < options.runs; ++run) {
        if (auto ran = RunNetLoad(modules, options.load, report); !ran) {
            fprintf(stderr, "NetBench failed: %s\n", ErrorCodeName(ran.Error()));
            return false;
        }

        if (run != 0 && report.totals.plaintextHash != hash) {
            fprintf(stderr, "NetBench failed: two runs with the same seed sent different bytes\n");
            return false;
        }

        hash = report.totals.plaintextHash;
        auto summary = TrySummarize(options.load, report);
        if (!summary) {
            fprintf(stderr, "NetBench failed: %s\n", ErrorCodeName(summary.Error()));
            return false;
        }

        runs[run] = summary.Value();
    }

    const NetLoadSummary combined = CombineRuns(Span<const NetLoadSummary>(runs, options.runs));
    if (options.isJson) {
        PrintJson(options, combined, report.totals);
    } else {
        PrintTable(options, combined, report.totals);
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
        {"--runs", &options.runs},
        {"--connections", &load.connections},
        {"--actors", &load.actors},
        {"--movers", &load.movers},
        {"--neighbors", &load.neighbors},
        {"--burst", &load.burstActors},
        {"--burst-level", &load.burstLevelActors},
        {"--crowd", &load.crowdActors},
        {"--crowd-movers", &load.crowdMovers},
        {"--tick-rate", &load.tickRate},
        {"--warm", &load.warmTicks},
        {"--ticks", &load.ticks},
        {"--send-rate", &load.sendRate},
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
        } else if (name == StringView("--map-side")) {
            auto side = TryParseDouble(value);
            isRead = side.IsOk();
            load.mapSide = isRead ? side.Value() : 0.0;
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

    return options.runs != 0 && options.runs <= NetLoadMaxRuns;
}

int RunMain(launch::ApplicationContext& context) noexcept {
    BenchOptions options;
    if (!Parse(context.Arguments(), options)) {
        fprintf(stderr, "NetBench: wrong arguments, see Programs/NetBench/Private/Main.cpp\n");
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
