#include "ServeScene.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Diagnostics/LogCategory.h>
#include <DedicatedServer/ServerLoop.h>
#include <Launch/Application.h>
#include <LogHost/LogHost.h>
#include <NetDiagnostics/NetMetricsWriter.h>
#include <NetGame/NetHost.h>
#include <NetLoad/NetLoadServe.h>
#include <NetSession/NetSessionServer.h>

namespace {

using namespace rocks;
using namespace rocks::net;

constexpr LogCategory LogNetBench{"NetBench"};

NetTickStats ReadLoopStats(void* context) noexcept {
    const ServerLoopStats& stats = static_cast<const ServerLoop*>(context)->Stats();
    return {.droppedTicks = stats.droppedTicks,
            .overrunTicks = stats.overrunTicks,
            .lastTickNs = stats.lastTickNanoseconds,
            .measuredHz = stats.measuredTickRate};
}

void Configure(void* context, EngineConfig& engine, TimeStepPolicy& timeStep) noexcept {
    static_cast<ServerLoop*>(context)->Configure(engine, timeStep);
}

void OnStarted(void* context, NetHost& host, World&) noexcept {
    host.SetTickStatsSource(&ReadLoopStats, context);
    Log::Info(LogNetBench, "The load scene is listening on {Address}",
              host.ServerSession()->Endpoint().LocalAddress());
}

bool Serve(ModuleLoader& modules, const NetLoadDesc& load, const NetAddress& address,
           bool exitsOnInputEnd) noexcept {
    ServerLoop loop;
    ServerLoopDesc desc;
    desc.tickRate = load.tickRate;
    if (exitsOnInputEnd) {
        desc.isExitRequested = &IsExitRequestedOrInputEnded;
    }

    auto served = loop.TryInitialize(desc);
    if (served) {
        served = ServeNetLoad(modules, load,
                              {.address = address,
                               .configure = &Configure,
                               .onStarted = &OnStarted,
                               .context = &loop});
    }

    if (!served) {
        Log::Error(LogNetBench, "The load scene stopped: {Error}", ErrorCodeName(served.Error()));
        return false;
    }

    const ServerLoopStats& stats = loop.Stats();
    Log::Info(LogNetBench,
              "The load scene stopped after {Ticks} ticks: {Dropped} dropped, {Overruns} over "
              "budget, slowest {Milliseconds:.2f} ms",
              stats.ticks, stats.droppedTicks, stats.overrunTicks,
              static_cast<double>(stats.maxTickNanoseconds) * 1.0e-6);
    return true;
}

} // namespace

int ServeScene(launch::ApplicationContext& context, const NetLoadDesc& load,
               const NetAddress& address, bool exitsOnInputEnd) noexcept {
    // 로그를 쓰는 일이 tick에 섞이지 않게 비동기로 한다.
    LogHost host(context.DefaultAllocator());
    if (!host.Start(LogSystemConfig::ForEngineHost(), nullptr, "NetBench")) {
        return 1;
    }

    bool isServed = false;
    {
        const LogInstallScope installed(host.System());
        isServed = Serve(context.Modules(), load, address, exitsOnInputEnd);
    }

    host.Stop();
    if (host.WriterAbandoned() || NetMetricsWriter::HasAbandoned()) {
        // 막힌 쓰기에 걸린 스레드가 할당기를 아직 쓴다.
        context.RequestExitWithoutStaticTeardown();
    }

    return isServed ? 0 : 1;
}
