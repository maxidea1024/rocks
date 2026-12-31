#include <SdkGame.h>

#include <DedicatedServer/DedicatedServerHost.h>
#include <Launch/EntryPoint.h>

namespace {

constexpr char ProgramName[] = "SdkGameServer";

// Runs the world without a window or a graphics device for the frames given by --frames.
int Run(rocks::launch::ApplicationContext& context) noexcept {
    bool populated = false;
    rocks::DedicatedServerDesc server;
    server.name = ProgramName;
    server.configureGame = &sdkgame::ConfigureGame;
    server.configureContext = &populated;
    const int code = rocks::RunDedicatedServer(context, server);
    if (code != 0) {
        return code;
    }
    return populated ? 0 : sdkgame::ExitNoMap;
}

const rocks::launch::ApplicationDescription& Describe() noexcept {
    static constexpr rocks::launch::ApplicationDescription Description{
        .name = ProgramName,
        .kind = rocks::launch::ApplicationKind::EngineHost,
        .settings = rocks::DedicatedServerApplicationSettings,
        .run = &Run};
    return Description;
}

} // namespace

ROCKS_IMPLEMENT_APPLICATION(Describe)
