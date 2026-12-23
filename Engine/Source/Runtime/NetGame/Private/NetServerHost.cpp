#include "NetServerHost.h"

#include "NetGameLog.h"
#include "NetHostShared.h"
#include "NetJoinOptions.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Crypto/KeyId.h>
#include <Engine/Engine.h>
#include <Gameplay/GameDirector.generated.h>
#include <Gameplay/GameDirector.h>
#include <Gameplay/GameInstance.generated.h>
#include <Gameplay/GameInstance.h>
#include <Gameplay/GameplayWorldSubsystem.h>
#include <NetGame/NetGameSettings.h>
#include <NetGame/NetGameStats.h>
#include <NetGame/NetPlayer.generated.h>
#include <NetSession/NetSessionSettings.h>
#include <World/World.h>
#include <math.h>

namespace rocks::net {
namespace {

// World의 고정 스텝에 맞는 tick rate다. 오류: 정수가 아니거나 범위 밖이면 InvalidArgument.
Result<uint16> TickRateOf(const World& world) noexcept {
    const double rate = 1.0 / world.Clock().Policy().fixedStepSeconds;
    const double rounded = round(rate);
    if (rounded < NetMinTickRate || rounded > NetMaxTickRate || fabs(rate - rounded) > 1e-6) {
        Log::Error(LogNetGame,
                   "A server needs a whole number of fixed steps per second between {Min} and "
                   "{Max}, not {Rate}",
                   NetMinTickRate, NetMaxTickRate, rate);
        return Result<uint16>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<uint16>::Success(static_cast<uint16>(rounded));
}

// 접속자의 값을 게임이 받는 꼴로 옮긴다. 글은 player와 아래 저장소를 가리킨다.
struct JoinInfoText {
    StringBuilder<1024> options{NetAllocator()};
    StringBuilder<64> address{NetAllocator()};
};

// 오류: 옵션의 글이 다른 옵션을 끼워 넣을 수 있으면 InvalidArgument, OutOfMemory.
Result<PlayerJoinInfo> MakeJoinInfo(NetSessionPlayer& player, bool masksAddresses,
                                    JoinInfoText& text) noexcept {
    using Made = Result<PlayerJoinInfo>;
    for (const NetSessionOption& option : player.Request().options.View()) {
        if (!IsNetJoinOption(option)) {
            return Made::Failure(ErrorCode::InvalidArgument);
        }

        if (auto written = text.options.TryAppendFormat("?{}={}", option.key, option.value);
            !written) {
            return Made::Failure(written.Error());
        }
    }

    const NetAddressText style = masksAddresses ? NetAddressText::Masked : NetAddressText::Full;
    if (auto written = player.Connection().RemoteAddress().AppendText(text.address, style);
        !written) {
        return Made::Failure(written.Error());
    }

    PlayerJoinInfo info;
    info.accountId = player.Account();
    info.displayName = player.Name();
    info.options = text.options.View();
    info.address = text.address.View();
    info.admin = (player.AuthFlags() & NetAuthAdmin) != 0;
    info.developer = (player.AuthFlags() & NetAuthDeveloper) != 0;
    return Made::Success(info);
}

} // namespace

NetServerHost::NetServerHost(NetHostShared& shared) noexcept : shared_(shared) {
}

NetServerHost::~NetServerHost() noexcept {
    if (listening_) {
        shared_.diagnostics.Remove(session_.Endpoint());
        shared_.SetRole(config::NetworkRole::Standalone);
    }
}

Result<void> NetServerHost::TryOpenWorld(World& world, const MapDesc& map) noexcept {
    auto opened = listening_ ? session_.TrySetWorld(map.name, map.options) : TryListen(world, map);
    if (!opened) {
        Log::Error(LogNetGame, "The server cannot take players into world {World}: {Error}",
                   map.name, ErrorCodeName(opened.Error()));
        return opened;
    }

    world_ = &world;
    UpdateTick();
    return opened;
}

Result<void> NetServerHost::TryListen(World& world, const MapDesc& map) noexcept {
    auto tickRate = TickRateOf(world);
    if (!tickRate) {
        return Result<void>::Failure(tickRate.Error());
    }

    NetHostDesc& host = shared_.desc;
    if (host.auth == nullptr && !shared_.AllowsUnverifiedPlayers()) {
        Log::Error(LogNetGame, "The server has no authentication provider and "
                               "net.server.allow_unverified_players is off");
        return Result<void>::Failure(ErrorCode::PermissionDenied);
    }

    NetSessionServerDesc desc;
    if (!host.serverKey.IsEmpty()) {
        desc.endpoint.serverKey = Move(host.serverKey);
    } else if (shared_.hasServerKey) {
        // 앞의 시작이 실패하면서 키를 썼다. 다른 키로 조용히 열지 않는다.
        Log::Error(LogNetGame, "The server key was used by a start that failed; configure it "
                               "again before opening another world");
        return Result<void>::Failure(ErrorCode::NotReady);
    } else {
        auto id = crypto::TryNewKeyId();
        auto key = id ? crypto::ChannelServerKey::TryGenerate(id.Value())
                      : Result<crypto::ChannelServerKey>::Failure(id.Error());
        if (!key) {
            return Result<void>::Failure(key.Error());
        }

        desc.endpoint.serverKey = Move(key.Value());
    }

    // 키를 먼저 넣어야 끝점의 값이 서버 것이 된다.
    if (shared_.settings != nullptr) {
        ApplyNetSessionSettings(desc);
    }

    desc.endpoint.stats.role = NetStatRole::Server;
    desc.endpoint.socket.memoryNetwork = host.memoryNetwork;
    desc.endpoint.socket.port = host.port >= 0                ? static_cast<uint16>(host.port)
                                : shared_.settings != nullptr ? NetServerPortSetting()
                                                              : NetDefaultGamePort;
    desc.tickRate = tickRate.Value();
    desc.schemaHash = host.schemaHash;
    desc.contentHash = host.contentHash;
    desc.worldName = map.name;
    desc.worldOptions = map.options;
    desc.serverName = host.serverName.IsEmpty() && shared_.settings != nullptr
                          ? NetServerNameSetting()
                          : host.serverName;
    desc.buildId = host.buildId;
    desc.auth = host.auth != nullptr ? host.auth : &unverified_;
    if (!IsNetSessionText(desc.serverName, NetMaxServerNameBytes)) {
        Log::Error(LogNetGame, "net.server.name is longer than {Limit} bytes or not plain text",
                   NetMaxServerNameBytes);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 통계의 칸은 끝점을 만들 때 정해진다.
    if (auto registered = TryRegisterNetGameStats(); !registered) {
        return registered;
    }

    if (auto ready = session_.TryInitialize(Move(desc), *this); !ready) {
        return ready;
    }

    if (auto added = shared_.diagnostics.TryAdd("server", session_.Endpoint()); !added) {
        return added;
    }

    shared_.diagnostics.SetTickRate(tickRate.Value());
    listening_ = true;
    shared_.SetRole(config::NetworkRole::Server);
    Log::Info(LogNetGame, "Server listens on {Address} at {Rate} ticks per second",
              session_.Endpoint().LocalAddress(), tickRate.Value());
    return Result<void>::Success();
}

void NetServerHost::CloseWorld(GameInstance& game, World& world) noexcept {
    const Engine& engine = game.GetEngine();
    const bool ending = engine.State() != EngineState::Running || engine.IsExitRequested();
    session_.CloseAll(ending ? NetCloseReason::ServerShutdown : NetCloseReason::Travel);
    for (uint32 index = 0; index < CloseSendCount && listening_; ++index) {
        Send();
    }

    // PlayerController는 World가 끝날 때 로그아웃했다(21.3절).
    players_.Clear();
    tickBase_ += world.Clock().FixedStepCount();
    world_ = nullptr;
}

void NetServerHost::UpdateTick() noexcept {
    const uint64 steps = tickBase_ + (world_ != nullptr ? world_->Clock().FixedStepCount() : 0);
    tick_ = NetTick(steps != 0 ? steps : 1);
}

void NetServerHost::Receive(GameInstance& game) noexcept {
    if (!listening_) {
        return;
    }

    UpdateTick();
    RecordTickStats();
    RemoveLeftPlayers(game);
    game_ = &game;
    auto received = session_.Receive(tick_);
    game_ = nullptr;
    RemoveLeftPlayers(game);
    if (!received) {
        HandleSocketFailure(received.Error());
    }
}

void NetServerHost::RecordTickStats() noexcept {
    if (shared_.tickStats == nullptr) {
        return;
    }

    const NetTickStats stats = shared_.tickStats(shared_.tickStatsContext);
    NetStatBlock& host = session_.Endpoint().Stats().Host();
    // 줄었으면 새로 시작한 루프다.
    const auto added = [](uint64 now, uint64 before) noexcept {
        return now >= before ? now - before : now;
    };
    host.Add(StatTickDropped, added(stats.droppedTicks, recordedTicks_.droppedTicks));
    host.Add(StatTickOverrun, added(stats.overrunTicks, recordedTicks_.overrunTicks));
    if (stats.lastTickNs != 0) {
        host.Record(StatTickDurationMs, static_cast<double>(stats.lastTickNs) * 1e-6);
    }

    if (stats.measuredHz > 0.0) {
        host.Set(StatTickMeasuredHz, stats.measuredHz);
    }

    recordedTicks_ = stats;
}

void NetServerHost::Send() noexcept {
    if (listening_) {
        if (auto sent = session_.Send(tick_); !sent) {
            HandleSocketFailure(sent.Error());
        }
    }
}

void NetServerHost::HandleSocketFailure(ErrorCode error) noexcept {
    // 아무도 들어올 수 없는 서버를 살려 두지 않는다.
    Log::Error(LogNetGame, "The server socket failed: {Error}; the engine will exit",
               ErrorCodeName(error));
    listening_ = false;
    shared_.diagnostics.Remove(session_.Endpoint());
    shared_.SetRole(config::NetworkRole::Standalone);
    shared_.engine->RequestExit();
}

Result<void> NetServerHost::ApproveJoin(NetSessionPlayer& player,
                                        StringBuilderBase& reason) noexcept {
    auto* gameplay = world_ != nullptr ? world_->GetSubsystem<GameplayWorldSubsystem>() : nullptr;
    if (gameplay == nullptr || gameplay->Director().IsNull() ||
        world_->State() != WorldState::Playing) {
        (void)reason.TryAppend("The server has no world to join right now");
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    JoinInfoText text;
    auto info = MakeJoinInfo(player, session_.Endpoint().MasksAddresses(), text);
    if (!info) {
        (void)reason.TryAppend("The join options are not allowed");
        return Result<void>::Failure(info.Error());
    }

    return world_->With<GameDirector>(gameplay->Director(), [&](GameDirector& director) noexcept {
        return director.ApproveJoin(info.Value(), reason);
    });
}

void NetServerHost::DescribeServer(NetServerStatus& status) noexcept {
    if (shared_.desc.handler != nullptr) {
        shared_.desc.handler->DescribeServer(status);
    }
}

void NetServerHost::OnPlayerReady(NetSessionPlayer& player) noexcept {
    auto started = LoginPlayer(player);
    if (started) {
        // 보낼 처음 상태가 생기는 NW6까지는 바로 시작한다.
        started = session_.TryStartPlayer(player);
    }

    if (started || player.Connection().State() != NetConnectionState::Open) {
        return;
    }

    // hook이 로그아웃시켰으면 실패가 아니라 게임의 결정이다.
    const bool refused = started.Error() == ErrorCode::Cancelled;
    Log::Warning(LogNetGame, "Player {Player} could not enter the world: {Error}", player.Id(),
                 ErrorCodeName(started.Error()));
    player.Connection().Close(refused ? NetCloseReason::Kicked : NetCloseReason::InternalError);
}

Result<void> NetServerHost::LoginPlayer(NetSessionPlayer& player) noexcept {
    JoinInfoText text;
    auto info = MakeJoinInfo(player, session_.Endpoint().MasksAddresses(), text);
    if (!info) {
        return Result<void>::Failure(info.Error());
    }

    ObjectRegistry& objects = shared_.engine->Objects();
    auto made = objects.NewObject<NetPlayer>(objects.OwnerAccess(), ObjectTypeIdOf<NetPlayer>());
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    // 로그인 hook이 접속자 목록에서 찾을 수 있게 먼저 넣는다.
    const ObjectHandle handle = made.Value().Handle();
    Entry entry;
    entry.player = Move(made.Value());
    entry.connectionId = player.Id();
    if (auto added = players_.TryPushBack(Move(entry)); !added) {
        return added;
    }

    auto ready = game_->WithPlayer<NetPlayer>(handle, [&](NetPlayer& value) noexcept {
        value.connectionId_ = player.Id();
        return value.SetJoinInfo(info.Value());
    });
    if (ready) {
        ready = game_->LoginPlayer(handle);
    }

    if (!ready) {
        RemoveEntry(handle);
    }

    return ready;
}

void NetServerHost::RemoveEntry(ObjectHandle player) noexcept {
    for (usize index = 0; index < players_.Size(); ++index) {
        if (players_[index].player.Handle() == player) {
            auto removed = players_.TryRemoveAt(index);
            (void)removed;
            return;
        }
    }
}

void NetServerHost::OnPlayerLeft(NetSessionPlayer& player) noexcept {
    // Send 중에도 온다. 그때는 게임 객체를 파괴할 수 없으므로 표시만 한다.
    for (Entry& entry : players_) {
        if (entry.connectionId == player.Id()) {
            entry.left = true;
            auto marked = rocks::detail::WithEngineObject<NetPlayer>(
                shared_.engine->Objects(), entry.player.Handle(),
                [](NetPlayer& value) noexcept { value.connectionId_ = 0; });
            (void)marked;
        }
    }
}

void NetServerHost::RemoveLeftPlayers(GameInstance& game) noexcept {
    usize index = 0;
    while (index < players_.Size()) {
        if (!players_[index].left) {
            ++index;
            continue;
        }

        // Logout hook이 도는 동안에는 목록에 있다.
        const ObjectHandle player = players_[index].player.Handle();
        auto loggedOut = game.LogoutPlayer(player);
        (void)loggedOut;
        RemoveEntry(player);
    }
}

} // namespace rocks::net
