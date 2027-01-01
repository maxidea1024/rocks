#include <NetBotTool/NetBotReport.h>

#include <Core/Text/Json.h>
#include <math.h>

namespace rocks::net {
namespace {

constexpr uint64 ReportVersion = 1;

constexpr const char* BuildName = ROCKS_BUILD_DEBUG         ? "debug"
                                  : ROCKS_BUILD_DEVELOPMENT ? "development"
                                                            : "release";

// 실패는 JsonWriter가 기억해 Finish가 돌려준다.
struct Json {
    explicit Json(StringBuilderBase& out, const JsonWriterOptions& options) noexcept
        : writer(out, options) {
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

    // 소수 셋째 자리까지다.
    void Real(StringView name, double value) noexcept {
        (void)writer.Key(name);
        (void)writer.Double(isfinite(value) ? round(value * 1e3) / 1e3 : 0.0);
    }

    void Text(StringView name, StringView value) noexcept {
        (void)writer.Key(name);
        (void)writer.String(value);
    }

    void Flag(StringView name, bool value) noexcept {
        (void)writer.Key(name);
        (void)writer.Bool(value);
    }

    // 비었으면 수만 적는다. 0으로 적으면 잰 값으로 읽힌다.
    void Spread(StringView name, const NetHistogram& values) noexcept {
        Begin(name);
        const uint64 count = values.Count();
        Count("count", count);
        if (count != 0) {
            Real("mean", values.Mean());
            Real("p50", values.Quantile(0.5));
            Real("p95", values.Quantile(0.95));
            Real("p99", values.Quantile(0.99));
            Real("max", values.maximum);
        }

        End();
    }

    JsonWriter writer;
};

double Percent(uint64 part, uint64 whole) noexcept {
    return whole == 0 ? 0.0 : 100.0 * static_cast<double>(part) / static_cast<double>(whole);
}

void WriteBots(const NetBotRun& run, Json& json) noexcept {
    const NetBotCrowdStatus& status = run.Status();
    json.Count("waiting", status.waiting);
    json.Count("joining", status.joining);
    json.Count("playing", status.playing);
    json.Count("returning", status.returning);
    json.Count("waiting_for_levels", status.waitingForLevels);
    json.Count("left", status.left);
    json.Count("failed", status.failed);
    json.Count("never_started", status.neverPlayed);
    json.Count("travels", status.travels);
    json.Begin("reasons");
    for (uint32 reason = 0; reason < NetCloseReasonCount; ++reason) {
        if (status.reasons[reason] != 0) {
            json.Count(NetCloseReasonName(static_cast<NetCloseReason>(reason)),
                       status.reasons[reason]);
        }
    }

    json.End();
    json.Count("errors", status.errors);
    if (status.errors != 0) {
        json.Text("last_error", ErrorCodeName(status.lastError));
    }

    // 잰 것이 없으면 적지 않는다. 0으로 적으면 늦지 않은 것으로 읽힌다.
    if (status.steps != 0) {
        json.Count("turns", status.steps);
        json.Count("late_turns", status.lateSteps);
        json.Count("stalled_turns", status.stalledSteps);
        json.Real("late_pct", Percent(status.lateSteps, status.steps));
        json.Real("longest_late_ms", status.longestLateMs);
    }

    json.Text("levels_file", NetBotLevelsFileName(run.LevelsFile()));
    if (!run.Failure().IsEmpty()) {
        json.Text("failure", run.Failure());
    }
}

StringView LevelSetName(NetBotLevels levels) noexcept {
    switch (levels) {
    case NetBotLevels::None:
        return "none";
    case NetBotLevels::Persistent:
        return "persistent";
    case NetBotLevels::All:
        return "all";
    }

    return "unknown";
}

void WriteConditions(const NetBotRun& run, Json& json) noexcept {
    const NetBotCrowdDesc& crowd = run.Desc().crowd;
    json.Begin("conditions");
    json.Count("bots", crowd.count);
    json.Count("threads", run.ThreadCount());
    json.Count("join_rate", crowd.joinRate);
    json.Count("tick_rate", run.ThreadCount() != 0 ? crowd.tickRate : 0);
    json.Count("seed", crowd.seed);
    json.Text("level_set", LevelSetName(crowd.levels));
    json.Begin("simulation");
    const NetSimulationConditions& line = crowd.conditions;
    json.Real("delay_ms", static_cast<double>(line.delayMs));
    json.Real("jitter_ms", static_cast<double>(line.jitterMs));
    json.Real("loss_pct", static_cast<double>(line.lossPercent));
    json.Real("loss_burst", static_cast<double>(line.lossBurst));
    json.Real("reorder_pct", static_cast<double>(line.reorderPercent));
    json.Real("duplicate_pct", static_cast<double>(line.duplicatePercent));
    json.End();
    json.End();
}

} // namespace

Result<void> WriteNetBotStatus(const NetBotRun& run, StringBuilderBase& out) noexcept {
    JsonWriterOptions options;
    options.compact = true;
    options.detectDuplicateKeys = false;
    Json json(out, options);
    (void)json.writer.BeginObject();
    json.Count("v", ReportVersion);
    json.Text("stage", NetBotRunStageName(run.Stage()));
    json.Real("time_s", static_cast<double>(run.RunningNs()) * 1e-9);
    WriteBots(run, json);
    json.End();
    return json.writer.Finish(); // 끝에 줄바꿈을 붙인다
}

Result<void> WriteNetBotReport(const NetBotRun& run, StringBuilderBase& out) noexcept {
    JsonWriterOptions options;
    options.detectDuplicateKeys = false;
    Json json(out, options);
    const NetBotCrowdStatus& status = run.Status();
    const double seconds = static_cast<double>(run.RunningNs()) * 1e-9;
    (void)json.writer.BeginObject();
    json.Count("v", ReportVersion);
    json.Flag("ok", !run.HasFailed());
    json.Text("ended_by", NetBotRunEndName(run.End()));
    json.Text("build", BuildName);
    json.Real("time_s", seconds);
    WriteConditions(run, json);
    json.Begin("server");
    json.Text("name", run.ServerName());
    json.Text("world", run.WorldName());
    json.Text("build", run.BuildId());
    json.End();
    json.Begin("bots");
    WriteBots(run, json);
    json.Count("playing_at_end", run.StatusBeforeLeaving().playing);
    json.Real("playing_s", static_cast<double>(status.playingNs) * 1e-9);
    json.End();
    json.Begin("received");
    json.Count("payload_bytes", status.receivedBytes);
    json.Count("state_frames", status.stateFrames);
    json.Count("rpc_frames", status.rpcFrames);
    json.Spread("state_gap_ms", status.stateGapMs);
    json.End();
    json.Spread("rtt_ms", status.rttMs);
    json.Begin("upstream");
    json.Count("probes", status.probes);
    if (status.probes != 0) {
        json.Real("loss_pct", Percent(status.lostProbes, status.probes));
    }

    json.End();
    json.Begin("levels");
    if (run.FollowedLevels().listed + run.FollowedLevels().waiting != 0) {
        json.Count("listed", run.FollowedLevels().listed);
        json.Count("waiting_on_server", run.FollowedLevels().waiting);
        // 봇들을 더한 것이다.
        json.Count("reported_by_bots", run.StatusBeforeLeaving().loadedLevels);
        json.Count("not_reported_by_bots", run.StatusBeforeLeaving().skippedLevels);
    }

    json.End();
    // 봇이 실제 클라이언트와 다른 점이다(7.58절). 값을 읽는 쪽이 모르면 잘못 견준다.
    json.Text("client_input", "none");
    json.Text("state", "stored, not applied");
    json.End();
    return json.writer.Finish(); // 끝에 줄바꿈을 붙인다
}

bool NetBotStatusWatch::IsDue(const NetBotRun& run, uint64 nowNs) noexcept {
    const NetBotCrowdStatus& status = run.Status();
    const uint32 counts[CountKinds] = {
        status.waiting, status.joining,   status.playing,         status.left,
        status.failed,  status.returning, status.waitingForLevels};
    bool isChanged = levels_ != run.LevelsFile();
    for (usize index = 0; index < CountKinds; ++index) {
        isChanged = isChanged || counts_[index] != counts[index];
    }

    const uint64 passedNs = nowNs - writtenNs_;
    const bool isDue = !hasWritten_ || stage_ != run.Stage() || passedNs >= IntervalNs ||
                       (isChanged && passedNs >= LeastNs);

    if (isDue) {
        hasWritten_ = true;
        writtenNs_ = nowNs;
        stage_ = run.Stage();
        levels_ = run.LevelsFile();
        for (usize index = 0; index < CountKinds; ++index) {
            counts_[index] = counts[index];
        }
    }

    return isDue;
}

} // namespace rocks::net
