#include <DedicatedServer/DedicatedServerHost.h>
#include <Gameplay/GameDirector.generated.h>
#include <Gameplay/GameDirector.h>
#include <Launch/EntryPoint.h>
#include <World/Actor.generated.h>
#include <World/World.h>

// 엔진의 전용 서버 샘플이다(Docs/Design/BuildTargets 3.7절 BS7c).
//
//   SandboxServer [--frames N] [--config <Engine.json5>] [--set=<target>=<value>]...
//
// 물리와 내비게이션이 있는 World 하나를 열고 Ctrl-C나 --frames까지 tick을 돌리며
// 접속을 받는다. port는 net.server.port(기본 7777)다.
namespace {

using namespace rocks;

constexpr char SandboxServerName[] = "SandboxServer";

// 플레이어가 들어올 자리 하나를 둔다.
Result<void> PopulateServerMap(World& world, PreparedLevel*, void*) noexcept {
    auto start = world.SpawnActor<PlayerStart>(SpawnParams::At(Transform::Identity()));
    return start ? Result<void>::Success() : Result<void>::Failure(start.Error());
}

Result<void> ConfigureServerGame(GameInstanceConfig& game, void*) noexcept {
    // 설정이 고른 레벨 대신 코드로 만든 맵을 연다.
    game.defaultMap = MapDesc{};
    game.defaultMap.name = "SandboxServer";
    game.defaultMap.populate = &PopulateServerMap;
    return Result<void>::Success();
}

int Run(launch::ApplicationContext& context) noexcept {
    DedicatedServerDesc server;
    server.name = SandboxServerName;
    server.configureGame = &ConfigureServerGame;
    return RunDedicatedServer(context, server);
}

const launch::ApplicationDescription& Describe() noexcept {
    static constexpr launch::ApplicationDescription Description{
        .name = SandboxServerName,
        .kind = launch::ApplicationKind::EngineHost,
        .settings = DedicatedServerApplicationSettings,
        .run = &Run};
    return Description;
}

} // namespace

ROCKS_IMPLEMENT_APPLICATION(Describe)
