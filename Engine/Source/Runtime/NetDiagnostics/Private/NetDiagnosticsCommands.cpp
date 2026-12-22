#include "NetDiagnosticsCommands.h"

#include <Config/CVar.h>
#include <Config/ConfigContext.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <NetDiagnostics/NetDiagnostics.h>

namespace rocks::net {
namespace net_diagnostics_detail {
namespace {

constexpr int32 MaxFreezeMilliseconds = 60'000;

constinit CVar<String> CaptureDirectoryVar =
    cvar::Var("net.capture.directory", "Saved/NetCaptures")
        .Help("Folder of packet capture files (.rnetcap). Created when a capture is written.")
        .ConsoleReadOnly();
constinit CVar<int32> MaxDumpsVar =
    cvar::Var("net.capture.max_dumps", 6)
        .Help("Captures written per minute after abnormal closes. 0 turns that off.")
        .Range(0, 600)
        .Clamp();

// 대상이 없으면 안내를 쓰고 null이다.
NetDiagnostics* DiagnosticsOf(cvar::CommandContext& context) noexcept {
    NetDiagnostics* diagnostics = context.Target<NetDiagnostics>();
    if (diagnostics == nullptr) {
        (void)context.Write("no network endpoint is running\n");
    }

    return diagnostics;
}

Result<void> FinishReport(cvar::CommandContext& context, Result<void>&& described,
                          const StringBuilderBase& text) noexcept {
    if (!described && described.Error() == ErrorCode::NotFound) {
        return context.Write("no such connection\n");
    }

    if (!described) {
        return Move(described);
    }

    return context.Write(text.View());
}

Result<void> FinishFile(cvar::CommandContext& context, const Result<String>& path) noexcept {
    StringBuilder<> text(context.GetAllocator());
    auto written = path ? text.TryAppendFormat("wrote {}\n", path.Value().View())
                        : text.TryAppendFormat("capture failed: {}\n", ErrorCodeName(path.Error()));
    if (!written) {
        return written;
    }

    return context.Write(text.View());
}

Result<void> RunConnections(cvar::CommandContext& context) noexcept {
    NetDiagnostics* diagnostics = DiagnosticsOf(context);
    if (diagnostics == nullptr) {
        return Result<void>::Success();
    }

    StringBuilder<> text(context.GetAllocator());
    return FinishReport(context, diagnostics->DescribeConnections(text), text);
}

Result<void> RunConnection(cvar::CommandContext& context, StringView target) noexcept {
    NetDiagnostics* diagnostics = DiagnosticsOf(context);
    if (diagnostics == nullptr) {
        return Result<void>::Success();
    }

    StringBuilder<> text(context.GetAllocator());
    return FinishReport(context, diagnostics->DescribeConnection(text, target), text);
}

Result<void> RunStats(cvar::CommandContext& context, StringView area) noexcept {
    NetDiagnostics* diagnostics = DiagnosticsOf(context);
    if (diagnostics == nullptr) {
        return Result<void>::Success();
    }

    StringBuilder<> text(context.GetAllocator());
    return FinishReport(context, diagnostics->DescribeStats(text, area), text);
}

Result<void> RunResetStats(cvar::CommandContext& context) noexcept {
    if (NetDiagnostics* diagnostics = DiagnosticsOf(context)) {
        diagnostics->ResetStats();
    }

    return Result<void>::Success();
}

Result<void> RunSimulation(cvar::CommandContext& context) noexcept {
    NetDiagnostics* diagnostics = DiagnosticsOf(context);
    if (diagnostics == nullptr) {
        return Result<void>::Success();
    }

    StringBuilder<> text(context.GetAllocator());
    return FinishReport(context, diagnostics->DescribeSimulation(text), text);
}

// "<연결> <preset>"
Result<void> RunConnectionSimulation(cvar::CommandContext& context, StringView arguments) noexcept {
    NetDiagnostics* diagnostics = DiagnosticsOf(context);
    if (diagnostics == nullptr) {
        return Result<void>::Success();
    }

    const usize space = arguments.Find(" ", StringComparison::CaseSensitive);
    if (space != IndexNone) {
        const StringView target = arguments.SliceBytes(0, space);
        const StringView wanted =
            arguments.SliceBytes(space + 1, arguments.ByteCount() - space - 1);
        for (uint8 value = 0; value < NetSimulationPresetCount; ++value) {
            const NetSimulationPreset preset = static_cast<NetSimulationPreset>(value);
            if (wanted == StringView(NetSimulationPresetName(preset))) {
                auto applied = diagnostics->TrySetConnectionSimulation(
                    target, NetSimulationPresetConditions(preset));
                if (applied) {
                    return Result<void>::Success();
                }

                return context.Write(applied.Error() == ErrorCode::NotFound
                                         ? "no such connection\n"
                                         : "the condition simulator is not available\n");
            }
        }
    }

    return context.Write(
        "usage: net.sim.conn <connection> None|Good|Average|Poor|Mobile|Terrible\n");
}

Result<void> RunFreeze(cvar::CommandContext& context, int32 milliseconds) noexcept {
    if (milliseconds < 0 || milliseconds > MaxFreezeMilliseconds) {
        return context.Write("usage: net.sim.freeze <milliseconds up to 60000>\n");
    }

    if (NetDiagnostics* diagnostics = DiagnosticsOf(context)) {
        diagnostics->FreezeSimulation(static_cast<uint32>(milliseconds));
    }

    return Result<void>::Success();
}

Result<void> RunRebind(cvar::CommandContext& context, StringView endpointName) noexcept {
    NetDiagnostics* diagnostics = DiagnosticsOf(context);
    if (diagnostics == nullptr) {
        return Result<void>::Success();
    }

    // 이름을 빠뜨렸을 때 서버의 소켓을 바꾸지 않는다.
    if (endpointName.IsEmpty()) {
        return context.Write("usage: net.sim.rebind <endpoint>\n");
    }

    auto rebound = diagnostics->TryRebind(endpointName);
    if (rebound) {
        return Result<void>::Success();
    }

    return context.Write(rebound.Error() == ErrorCode::NotFound ? "no such endpoint\n"
                                                                : "the socket did not reopen\n");
}

Result<void> RunFailPath(cvar::CommandContext& context, StringView target) noexcept {
    NetDiagnostics* diagnostics = DiagnosticsOf(context);
    if (diagnostics == nullptr) {
        return Result<void>::Success();
    }

    auto failed = diagnostics->TryFailPath(target);
    if (failed) {
        return Result<void>::Success();
    }

    return context.Write(failed.Error() == ErrorCode::NotFound
                             ? "no such connection\n"
                             : "the condition simulator is not available\n");
}

// "start [끝점|연결]", "stop", "dump <연결>"
Result<void> RunCapture(cvar::CommandContext& context, StringView arguments) noexcept {
    NetDiagnostics* diagnostics = DiagnosticsOf(context);
    if (diagnostics == nullptr) {
        return Result<void>::Success();
    }

    const usize space = arguments.Find(" ", StringComparison::CaseSensitive);
    const StringView action = space == IndexNone ? arguments : arguments.SliceBytes(0, space);
    const StringView target =
        space == IndexNone ? StringView()
                           : arguments.SliceBytes(space + 1, arguments.ByteCount() - space - 1);
    if (action == StringView("start")) {
        auto started = diagnostics->TryStartCapture(target);
        if (started) {
            return context.Write("capturing\n");
        }

        if (started.Error() == ErrorCode::Unsupported) {
            return context.Write("captures are not available in this build\n");
        }

        return context.Write(started.Error() == ErrorCode::AlreadyExists
                                 ? "a capture is already running\n"
                                 : "no such endpoint or connection\n");
    }

    if (action == StringView("stop")) {
        return FinishFile(context, diagnostics->TryStopCapture());
    }

    if (action == StringView("dump")) {
        return FinishFile(context, diagnostics->TryDumpCapture(target));
    }

    return context.Write("usage: net.capture start [endpoint|connection] | stop | dump "
                         "<connection>\n");
}

constinit cvar::ConsoleCommand ConnectionsCommand =
    cvar::Command<&RunConnections>("net.conns").Help("List the network connections");
constinit cvar::ConsoleCommand ConnectionCommand =
    cvar::Command<&RunConnection>("net.conn")
        .Help("Print one connection and its event history: net.conn 3, net.conn server:3");
constinit cvar::ConsoleCommand StatsCommand =
    cvar::Command<&RunStats>("net.stats")
        .Help("Print the network statistics that have a value: net.stats, net.stats packet");
constinit cvar::ConsoleCommand ResetStatsCommand =
    cvar::Command<&RunResetStats>("net.stats.reset").Help("Restart the accumulated statistics");
constinit cvar::ConsoleCommand SimulationCommand =
    cvar::Command<&RunSimulation>("net.sim")
        .Help("Print the simulated network conditions of every endpoint")
        .Cheat();
constinit cvar::ConsoleCommand ConnectionSimulationCommand =
    cvar::Command<&RunConnectionSimulation>("net.sim.conn")
        .Help("Simulate a preset for one connection: net.sim.conn 3 Poor")
        .Cheat();
constinit cvar::ConsoleCommand FreezeCommand =
    cvar::Command<&RunFreeze>("net.sim.freeze")
        .Help("Send and receive nothing for some milliseconds: net.sim.freeze 500")
        .Cheat();
constinit cvar::ConsoleCommand RebindCommand =
    cvar::Command<&RunRebind>("net.sim.rebind")
        .Help("Reopen the socket of an endpoint on another port: net.sim.rebind client")
        .Cheat();
constinit cvar::ConsoleCommand FailPathCommand =
    cvar::Command<&RunFailPath>("net.sim.fail_path")
        .Help("Drop everything to and from the current address of a connection: net.sim.fail_path "
              "3. net.sim.conn 3 None ends it.")
        .Cheat();
constinit cvar::ConsoleCommand CaptureCommand =
    cvar::Command<&RunCapture>("net.capture")
        .Help("Record plain packets to a file: net.capture start [endpoint], net.capture stop, "
              "net.capture dump 3");

} // namespace

Span<cvar::ConsoleCommand* const> Commands() noexcept {
    static cvar::ConsoleCommand* const List[] = {
        &ConnectionsCommand, &ConnectionCommand, &StatsCommand,
        &ResetStatsCommand,  &SimulationCommand, &ConnectionSimulationCommand,
        &FreezeCommand,      &CaptureCommand,    &RebindCommand,
        &FailPathCommand,
    };
    return Span<cvar::ConsoleCommand* const>(List);
}

StringView CaptureDirectorySetting() noexcept {
    return CaptureDirectoryVar.Get();
}

uint32 MaxDumpsSetting() noexcept {
    return static_cast<uint32>(MaxDumpsVar.Get());
}

} // namespace net_diagnostics_detail

Result<void> RegisterNetDiagnosticsSettings(config::ConfigContext& context) noexcept {
    using namespace net_diagnostics_detail;
    return context.Register(CaptureDirectoryVar, MaxDumpsVar, ConnectionsCommand, ConnectionCommand,
                            StatsCommand, ResetStatsCommand, SimulationCommand,
                            ConnectionSimulationCommand, FreezeCommand, CaptureCommand,
                            RebindCommand, FailPathCommand);
}

} // namespace rocks::net
