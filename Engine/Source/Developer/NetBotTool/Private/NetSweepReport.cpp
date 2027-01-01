#include <NetBotTool/NetSweep.h>

#include <Core/Math/MathUtility.h>
#include <Core/Text/Json.h>
#include <math.h>

namespace rocks::net {
namespace {

constexpr uint64 ResultVersion = 1;
constexpr StringView SceneProgram = "NetBench";

Span<const NetSweepMetric> MetricsOf(const NetSweepPlan& plan) noexcept {
    return plan.measuresJoin ? NetSweepJoinMetrics() : NetSweepSteadyMetrics();
}

// 점의 값이 있는지다. 도중에 실패한 점에서 앞의 실행만으로 가운데 값을 내지 않는다.
bool HasValues(const NetSweepPoint& point) noexcept {
    return point.usedRuns != 0 &&
           (point.verdict == NetSweepVerdict::Measured || point.verdict == NetSweepVerdict::Limit);
}

// 실제 플레이가 아니라 만든 장면의 값인지다.
bool IsScene(const NetSweepPlan& plan) noexcept {
    return plan.program.View() == SceneProgram;
}

// 실패는 JsonWriter가 기억해 Finish가 돌려준다.
struct Json {
    explicit Json(StringBuilderBase& out) noexcept
        : writer(out, JsonWriterOptions{.detectDuplicateKeys = false}) {
    }

    void Begin(StringView name) noexcept {
        (void)writer.Key(name);
        (void)writer.BeginObject();
    }

    void End() noexcept {
        (void)writer.EndObject();
    }

    void Count(StringView name, uint64 value) noexcept {
        (void)writer.Key(name);
        (void)writer.UInt64(value);
    }

    // 알 수 없는 값은 null이다. 0으로 적으면 잰 값으로 읽힌다.
    void Real(StringView name, double value) noexcept {
        (void)writer.Key(name);
        (void)(isfinite(value) ? writer.Double(round(value * 1e4) / 1e4) : writer.Null());
    }

    void Text(StringView name, StringView value) noexcept {
        (void)writer.Key(name);
        (void)writer.String(value);
    }

    void TextIfAny(StringView name, StringView value) noexcept {
        if (!value.IsEmpty()) {
            Text(name, value);
        }
    }

    JsonWriter writer;
};

void WriteCores(StringView name, uint64 cores, Json& json) noexcept {
    (void)json.writer.Key(name);
    (void)json.writer.BeginArray();
    for (uint32 core = 0; core < 64; ++core) {
        if ((cores >> core & 1) != 0) {
            (void)json.writer.UInt64(core);
        }
    }

    (void)json.writer.EndArray();
}

Result<void> WriteConditions(const NetSweepDesc& desc, const NetSweepRecord& record,
                             Json& json) noexcept {
    const NetSweepPlan& plan = *desc.plan;
    json.Begin("conditions");
    json.TextIfAny("commit", desc.commit);
    json.Text("build", record.build.View());
    json.Text("configuration", record.configuration.View());
    json.TextIfAny("cpu", record.cpu.View());
    json.Count("logical_processors", record.logicalProcessors);
    json.Text("os", record.os.View());
    json.Real("idle_cpu_cores", record.idleCpuCores);
    json.Real("allowed_other_cpu_cores", plan.otherCpuCores);
    if (plan.serverCores != 0) {
        WriteCores("server_processors", plan.serverCores, json);
        WriteCores("bot_processors", plan.botCores, json);
    }

    json.Text("server", plan.program.View());
    (void)json.writer.Key("server_arguments");
    (void)json.writer.BeginArray();
    for (const String& argument : plan.arguments) {
        (void)json.writer.String(argument.View());
    }

    (void)json.writer.EndArray();
    json.Begin("base");
    for (const NetSweepSetting& setting : plan.base) {
        json.Text(setting.name.View(), setting.value.View());
    }

    json.End();
    json.Begin("pass");
    for (const NetSweepPass& pass : plan.passes) {
        json.Text(pass.name.View(), pass.pattern.View());
    }

    json.End();
    // 점의 connections가 다르면 그에 따라 달라지는 것도 있다.
    Array<NetSweepSetting> settings(NetAllocator());
    NetSweepValues base(NetAllocator());
    if (auto made = TryMakeNetSweepValues(plan, nullptr, 0, base); !made) {
        return made;
    }

    const uint32 connections = ReadNetSweepNumber(plan, base.View(), NetSweepConnections, 0);
    if (auto listed = AppendNetSweepSettings(connections, settings); !listed) {
        return listed;
    }

    json.Begin("settings_at_base");
    for (const NetSweepSetting& setting : settings) {
        json.Text(setting.name.View(), setting.value.View());
    }

    json.End();
    json.Text("levels", plan.levels == NetBotLevels::None  ? StringView("none")
                        : plan.levels == NetBotLevels::All ? StringView("all")
                                                           : StringView("persistent"));
    json.Count("warm_seconds", plan.warmSeconds);
    json.Count("measure_seconds", plan.measureSeconds);
    json.Count("runs", plan.runs);
    json.End();
    return Result<void>::Success();
}

void WriteAttempt(const NetSweepPlan& plan, const NetSweepPoint& point,
                  const NetSweepAttempt& attempt, Json& json) noexcept {
    const NetSweepRunResult& result = attempt.result;
    StringBuilder<> files(NetAllocator());
    (void)files.TryAppendFormat("points/{}-{}-{}", point.number, attempt.run, attempt.attempt);
    (void)json.writer.BeginObject();
    json.Count("run", attempt.run);
    json.Count("attempt", attempt.attempt);
    json.Text("files", files.View());
    json.Text("verdict", NetSweepVerdictName(result.verdict));
    json.TextIfAny("why", result.why.View());
    // 값을 잰 동안의 것이다.
    json.Real("other_cpu_cores", result.noise.otherCpuCores);
    json.Count("bot_turns", result.noise.turns);
    json.Count("late_bot_turns", result.noise.lateTurns);
    json.Count("stalled_bot_turns", result.noise.stalledTurns);
    json.Begin("bots");
    json.Count("playing", result.bots.playing);
    json.Count("errors", result.bots.errors);
    json.Real("longest_late_ms", result.bots.longestLateMs);
    json.Begin("reasons");
    for (uint8 code = 0; code < NetCloseReasonCount; ++code) {
        if (result.bots.reasons[code] != 0) {
            json.Count(NetCloseReasonName(static_cast<NetCloseReason>(code)),
                       result.bots.reasons[code]);
        }
    }

    json.End();
    json.End();
    if (attempt.IsUsed()) {
        json.Text("longest_stage", NetStageNames[result.load.longestStage]);
        json.Begin("values");
        const Span<const NetSweepMetric> metrics = MetricsOf(plan);
        for (usize metric = 0; metric < metrics.Size(); ++metric) {
            json.Real(metrics[metric].name, result.numbers[metric]);
        }

        json.End();
    }

    json.End();
}

Result<void> WritePoint(const NetSweepPlan& plan, const NetSweepPoint& point, Json& json) noexcept {
    (void)json.writer.BeginObject();
    json.Count("number", point.number);
    json.Begin("changed");
    if (point.axis != nullptr) {
        json.Text(plan.base[point.axis->setting].name.View(),
                  point.axis->values[point.index].View());
    }

    json.End();
    json.Text("verdict", NetSweepVerdictName(point.verdict));
    json.TextIfAny("why", point.why.View());
    json.Count("attempts", point.attempts.Size());
    json.Count("used_runs", point.usedRuns);
    json.Count("over_budget_runs", point.overRuns);
    if (HasValues(point)) {
        json.Begin("values");
        const Span<const NetSweepMetric> metrics = MetricsOf(plan);
        for (usize metric = 0; metric < metrics.Size(); ++metric) {
            auto summary = SummarizeNetSweep(point, metric);
            if (!summary) {
                return Result<void>::Failure(summary.Error());
            }

            json.Begin(metrics[metric].name);
            json.Real("median", summary.Value().median);
            json.Real("min", summary.Value().least);
            json.Real("max", summary.Value().most);
            if (metrics[metric].isCalculated) {
                (void)json.writer.Key("calculated");
                (void)json.writer.Bool(true);
            }

            json.End();
        }

        json.End();
    }

    (void)json.writer.Key("runs");
    (void)json.writer.BeginArray();
    for (const NetSweepAttempt& attempt : point.attempts) {
        WriteAttempt(plan, point, attempt, json);
    }

    (void)json.writer.EndArray();
    json.End();
    return Result<void>::Success();
}

// 표에 싣는 것이다. 나머지는 result.json에 있다.
struct Column {
    StringView metric;
    StringView title;
    double scale = 1.0;
};

constexpr Column SteadyColumns[] = {{"cpu_cores", "CPU cores"},
                                    {"network_cores", "network cores"},
                                    {"tick_p50_ms", "tick p50 ms"},
                                    {"tick_p99_ms", "tick p99 ms"},
                                    {"tick_max_ms", "tick max ms"},
                                    {"network_p99_ms", "network p99 ms"},
                                    {"net_mib", "network MiB"},
                                    {"sent_bps_per_connection", "sent kbit/s each", 1e-3},
                                    {"received_bps_per_connection", "received kbit/s each", 1e-3},
                                    {"overrun_ticks", "overrun ticks"},
                                    {"dropped_ticks", "dropped ticks"},
                                    {"workers", "workers"}};

constexpr Column JoinColumns[] = {
    {"join_seconds", "join s"},
    {"measured_seconds", "measured s"},
    {"joins", "joins"},
    {"tick_p99_ms", "tick p99 ms"},
    {"tick_max_ms", "tick max ms"},
    {"sync_p95_ms_worst_window", "sync p95 ms (worst window)"},
    {"cpu_ms_per_join_least", "CPU ms per join, at least (calculated)"},
    {"cpu_ms_per_join_most", "at most (calculated)"},
    {"sent_bytes_per_join", "sent KiB per join (calculated)", 1.0 / 1024.0},
    {"dropped_ticks", "dropped ticks"},
    {"workers", "workers"}};

Result<void> AppendCell(const NetSweepPoint& point, const Column& column,
                        Span<const NetSweepMetric> metrics, StringBuilderBase& out) noexcept {
    if (!HasValues(point)) {
        return out.TryAppend(" - |");
    }

    usize metric = 0;
    while (metric + 1 < metrics.Size() && metrics[metric].name != column.metric) {
        ++metric;
    }

    auto summary = SummarizeNetSweep(point, metric);
    if (!summary) {
        return Result<void>::Failure(summary.Error());
    }

    const double median = summary.Value().median * column.scale;
    return isfinite(median) ? out.TryAppendFormat(" {:.2f} |", median) : out.TryAppend(" - |");
}

Result<void> AppendRow(const NetSweepPlan& plan, const NetSweepPoint& point,
                       Span<const Column> columns, StringBuilderBase& out) noexcept {
    auto written = point.axis != nullptr
                       ? out.TryAppendFormat("| {} | {} = {} | {} |", point.number,
                                             plan.base[point.axis->setting].name,
                                             point.axis->values[point.index],
                                             NetSweepVerdictName(point.verdict))
                       : out.TryAppendFormat("| {} | base | {} |", point.number,
                                             NetSweepVerdictName(point.verdict));
    if (!written) {
        return written;
    }

    for (const Column& column : columns) {
        if (auto added = AppendCell(point, column, MetricsOf(plan), out); !added) {
            return added;
        }
    }

    return out.TryAppendFormat(" {} of {} | {} |\n", point.usedRuns, point.attempts.Size(),
                               point.why.View());
}

Result<void> AppendSkipped(const NetSweepPlan& plan, const NetSweepSkipped& skipped,
                           StringBuilderBase& out) noexcept {
    (void)out.TryAppendFormat("\nNot measured, because a lighter load was already the limit: {} =",
                              plan.base[skipped.axis->setting].name);
    StringView lead = " ";
    for (usize index = skipped.first; index < skipped.axis->values.Size(); ++index) {
        if (index != skipped.axis->baseIndex) {
            (void)out.TryAppendFormat("{}{}", lead, skipped.axis->values[index]);
            lead = ", ";
        }
    }

    return out.TryAppend("\n");
}

} // namespace

Result<NetSweepSummary> SummarizeNetSweep(const NetSweepPoint& point, usize metric) noexcept {
    Array<double> values(NetAllocator());
    for (const NetSweepAttempt& attempt : point.attempts) {
        if (!attempt.IsUsed()) {
            continue;
        }

        if (auto added = values.TryPushBack(attempt.result.numbers[metric]); !added) {
            return Result<NetSweepSummary>::Failure(added.Error());
        }
    }

    NetSweepSummary summary;
    summary.median = MedianOf(values.View());
    // 값이 있으면 MedianOf가 차례대로 놓았다.
    const bool isKnown = isfinite(summary.median);
    summary.least = isKnown ? values[0] : summary.median;
    summary.most = isKnown ? values.Last() : summary.median;
    return Result<NetSweepSummary>::Success(Move(summary));
}

Result<void> WriteNetSweepJson(const NetSweepDesc& desc, const NetSweepRecord& record,
                               StringBuilderBase& out) noexcept {
    const NetSweepPlan& plan = *desc.plan;
    Json json(out);
    (void)json.writer.BeginObject();
    json.Count("v", ResultVersion);
    // 서버와 봇이 한 기계를 나눠 쓴다. 용량의 근거로 쓰지 않는다.
    json.Text("setup", "local");
    json.Text("source", IsScene(plan) ? StringView("scene") : StringView("game"));
    json.Text("measure", plan.measuresJoin ? StringView("join") : StringView("steady"));
    (void)json.writer.Key("finished");
    (void)json.writer.Bool(record.isFinished);
    json.TextIfAny("ended", record.ended.View());
    if (auto written = WriteConditions(desc, record, json); !written) {
        return written;
    }

    (void)json.writer.Key("points");
    (void)json.writer.BeginArray();
    for (const NetSweepPoint& point : record.points) {
        if (auto written = WritePoint(plan, point, json); !written) {
            return written;
        }
    }

    (void)json.writer.EndArray();
    (void)json.writer.Key("not_measured");
    (void)json.writer.BeginArray();
    for (const NetSweepSkipped& skipped : record.skipped) {
        for (usize index = skipped.first; index < skipped.axis->values.Size(); ++index) {
            if (index != skipped.axis->baseIndex) {
                (void)json.writer.BeginObject();
                json.Text(plan.base[skipped.axis->setting].name.View(),
                          skipped.axis->values[index].View());
                json.End();
            }
        }
    }

    (void)json.writer.EndArray();
    json.End();
    return json.writer.Finish();
}

Result<void> WriteNetSweepTable(const NetSweepDesc& desc, const NetSweepRecord& record,
                                StringBuilderBase& out) noexcept {
    const NetSweepPlan& plan = *desc.plan;
    const auto line = [&](StringView name, StringView value) noexcept {
        if (!value.IsEmpty()) {
            (void)out.TryAppendFormat("- {}: {}\n", name, value);
        }
    };
    (void)out.TryAppendFormat("# {} of {}\n\n",
                              plan.measuresJoin ? StringView("Joining") : StringView("Capacity"),
                              plan.program);
    (void)out.TryAppend("The server and the bots shared one computer, so these numbers are not "
                        "evidence of a server's capacity.\n");
    if (IsScene(plan)) {
        (void)out.TryAppend("They come from a made-up scene, not from a game.\n");
    }

    (void)out.TryAppend("\n");
    line("Commit", desc.commit);
    line("Build", record.build.View());
    line("Configuration", record.configuration.View());
    line("CPU", record.cpu.View());
    (void)out.TryAppendFormat("- Logical processors: {}\n", record.logicalProcessors);
    line("System", record.os.View());
    if (isfinite(record.idleCpuCores)) {
        (void)out.TryAppendFormat("- CPU cores in use before the start: {:.2f}\n",
                                  record.idleCpuCores);
    } else {
        (void)out.TryAppend("- The CPU use of other programs is unknown on this computer, so a "
                            "disturbed run is not noticed.\n");
    }

    (void)out.TryAppendFormat("- {} runs, {} s to warm up, {} s measured\n", plan.runs,
                              plan.warmSeconds, plan.measureSeconds);
    (void)out.TryAppend("- Base:");
    for (const NetSweepSetting& setting : plan.base) {
        (void)out.TryAppendFormat(" {}={}", setting.name, setting.value);
    }

    (void)out.TryAppend("\n\nEach number is the median of the runs that were used.\n\n");
    const Span<const Column> columns =
        plan.measuresJoin ? Span<const Column>(JoinColumns) : Span<const Column>(SteadyColumns);
    (void)out.TryAppend("| Point | Changed | Verdict |");
    for (const Column& column : columns) {
        (void)out.TryAppendFormat(" {} |", column.title);
    }

    (void)out.TryAppend(" Runs used | Why |\n| ---: | --- | --- |");
    for (usize column = 0; column < columns.Size(); ++column) {
        (void)out.TryAppend(" ---: |");
    }

    (void)out.TryAppend(" ---: | --- |\n");
    for (const NetSweepPoint& point : record.points) {
        if (auto added = AppendRow(plan, point, columns, out); !added) {
            return added;
        }
    }

    for (const NetSweepSkipped& skipped : record.skipped) {
        if (auto added = AppendSkipped(plan, skipped, out); !added) {
            return added;
        }
    }

    if (!record.isFinished) {
        (void)out.TryAppendFormat("\nNot finished{}{}.\n",
                                  record.ended.IsEmpty() ? StringView() : StringView(": "),
                                  record.ended.View());
    }

    // 도중의 실패는 메모리뿐이고 마지막도 실패한다.
    return out.TryAppend("\nThe rest is in result.json and the raw files in points.\n");
}

} // namespace rocks::net
