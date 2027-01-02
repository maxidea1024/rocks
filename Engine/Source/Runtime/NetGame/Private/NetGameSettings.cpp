#include <NetGame/NetGameSettings.h>

#include "NetGameCommands.h"

#include <Base/Compiler.h>
#include <Config/CVar.h>
#include <Config/ConfigContext.h>
#include <Core/Text/String.h>
#include <NetSession/NetServerBrowser.h>

namespace rocks::net {
namespace {

constinit CVar<int32> ServerPortVar =
    cvar::Var("net.server.port", static_cast<int32>(NetDefaultGamePort))
        .Help("UDP port a server listens on. 0 lets the OS choose. Applies to servers started "
              "afterwards.")
        .Range(0, 65'535)
        .Clamp();
constinit CVar<bool> AllowUnverifiedPlayersVar =
    cvar::Var("net.server.allow_unverified_players", ROCKS_BUILD_RELEASE == 0)
        .Help("Let a server start without an authentication provider. Anyone can then join under "
              "any name.")
        .ConsoleReadOnly();
constinit CVar<String> ServerNameVar =
    cvar::Var("net.server.name", "")
        .Help("Name a server answers status queries with. Applies to servers started afterwards.");
constinit CVar<String> PlayerNameVar =
    cvar::Var("net.player.name", "Player").Help("Name used by net.open and net.connect.");
constinit CVar<String> ConnectVar =
    cvar::Var("net.connect", "")
        .Help("Server to join once the default map is open, such as 127.0.0.1:7777.")
        .ConsoleReadOnly();
constinit CVar<int32> StartTimeoutVar =
    cvar::Var("net.client.start_timeout_ms", static_cast<int32>(NetDefaultStartTimeoutMs))
        .Help("Milliseconds a client waits for its player controller and its assets after the "
              "server let it start. It starts without the assets that are left, and leaves the "
              "server when anything else is missing. 0 waits forever.")
        .Range(0, 3'600'000)
        .Clamp();
constinit CVar<int32> ServerStartTimeoutVar =
    cvar::Var("net.session.start_timeout_ms", static_cast<int32>(NetDefaultServerStartTimeoutMs))
        .Help("Milliseconds a server waits for a player that entered the world to load its levels "
              "and to receive the first state. A player that takes longer is removed. 0 waits "
              "forever and is meant for development; release servers use the default instead.")
        .Range(0, 3'600'000)
        .Clamp();
constinit CVar<int32> OverlayVar =
    cvar::Var("net.overlay", 0)
        .Help("Network information on the screen: 0 off, 1 one line, 2 connections, 3 details.")
        .Range(0, 3)
        .Clamp();
constinit CVar<bool> TrustAnyKeyVar =
    cvar::Var("net.dev.trust_any_key", ROCKS_BUILD_RELEASE == 0)
        .Help("Connect with the public key the server itself reports when none is known. Open to "
              "a man in the middle; meant for development and LAN play.")
        .ConsoleReadOnly();
#if !ROCKS_BUILD_RELEASE
constinit CVar<bool> SkipContentCheckVar =
    cvar::Var("net.dev.skip_content_check", false)
        .Help("Let clients join whose levels and prefabs were cooked from other content, or whose "
              "content cannot be compared because it is not cooked. Objects placed in levels may "
              "then be missing or wrong. Applies to servers started afterwards.");
constinit CVar<bool> LogRpcVar =
    cvar::Var("net.debug.log_rpc", false)
        .Help("Log every RPC this game calls, drops or runs, with its arguments. At most 200 lines "
              "in a second; the rest are only counted.");
#endif

#if ROCKS_WITH_NET_BOTS
constinit CVar<int32> BotsCountVar =
    cvar::Var("net.bots.count", 0)
        .Help("Bots that a dedicated server runs in its own process. They join through a socket "
              "like players and take their places, receive what a player would, and send no "
              "input. Applies to servers started afterwards.")
        .Range(0, static_cast<int32>(NetMaxServerBots))
        .Clamp()
        .ConsoleReadOnly();
#endif

constexpr NetReplicationSettings Defaults{};

constinit CVar<int32> MaxObjectsVar =
    cvar::Var("net.repl.max_objects", static_cast<int32>(Defaults.maxObjects))
        .Help("Replicated objects a server world can hold. Applies to worlds opened afterwards.")
        .Range(2, 1'048'576)
        .Clamp()
        .ConsoleReadOnly();
constinit CVar<int32> MaxGroupsVar =
    cvar::Var("net.repl.max_groups", static_cast<int32>(Defaults.maxGroups))
        .Help("Replication groups a server world can hold. Applies to worlds opened afterwards.")
        .Range(1, 65'536)
        .Clamp()
        .ConsoleReadOnly();
constinit CVar<int32> MaxTokensVar =
    cvar::Var("net.repl.max_tokens", static_cast<int32>(Defaults.maxTokens))
        .Help("Names, assets and classes a server world sends as numbers. The rest is sent whole "
              "every time. Applies to worlds opened afterwards.")
        .Range(0, 65'535)
        .Clamp()
        .ConsoleReadOnly();
constinit CVar<bool> SkipUntouchedVar =
    cvar::Var("net.repl.skip_untouched", Defaults.skipUntouched)
        .Help("Do not send actors placed in a level while they are as they were saved. Turn it off "
              "to find out whether a client loaded other values than the server. Applies to "
              "worlds opened afterwards.");
constinit CVar<int32> MaxNewNamesVar =
    cvar::Var("net.repl.max_new_names", static_cast<int32>(Defaults.maxNewNames))
        .Help("Names a client takes from a server that this process did not know. A server that "
              "sends more is left. Applies to worlds opened afterwards.")
        .Range(1, 16'777'216)
        .Clamp()
        .ConsoleReadOnly();
constinit CVar<int32> AssetWaitWarnVar =
    cvar::Var("net.repl.asset_wait_warn", static_cast<int32>(Defaults.assetWaitWarnMs))
        .Help("Milliseconds after which a client warns that a prefab the server spawned from is "
              "still loading.")
        .Range(0, 3'600'000)
        .Clamp();
constinit CVar<double> RpcRateVar =
    cvar::Var("net.rpc.default_rate", Defaults.rpc.defaultRate)
        .Help("Calls per second of a Server RPC that does not say its own NetRateLimit. A client "
              "drops the calls beyond it; a server delays the reliable ones and drops the others.")
        .Range(0.1, 100'000.0)
        .Clamp();
constinit CVar<int32> RpcBurstVar =
    cvar::Var("net.rpc.default_burst", static_cast<int32>(Defaults.rpc.defaultBurst))
        .Help("Calls of such an RPC that may come at once.")
        .Range(1, 1'000'000)
        .Clamp();
constinit CVar<double> RpcMaxPerSecondVar =
    cvar::Var("net.rpc.max_per_second", Defaults.rpc.maxPerSecond)
        .Help("RPC calls per second that one client may send. Twice as many may come at once.")
        .Range(1.0, 1'000'000.0)
        .Clamp();
constinit CVar<double> RpcMaxBytesVar =
    cvar::Var("net.rpc.max_bytes_per_second", Defaults.rpc.maxBytesPerSecond)
        .Help("Bytes of RPC calls per second that one client may send. Twice as many may come at "
              "once.")
        .Range(64.0, 100'000'000.0)
        .Clamp();
constinit CVar<double> RpcFloodFactorVar =
    cvar::Var("net.rpc.flood_factor", Defaults.rpc.floodFactor)
        .Help("A server removes a client that sends this many times more RPC calls than a limit "
              "allows, two seconds in a row.")
        .Range(1.0, 1000.0)
        .Clamp();
constinit CVar<int32> RpcMaxPendingBytesVar =
    cvar::Var("net.rpc.max_pending_bytes", static_cast<int32>(Defaults.rpc.maxPendingBytes))
        .Help("Bytes of reliable RPC calls that may wait for the other side. A connection that "
              "needs more is closed.")
        .Range(1024, 64 * 1024 * 1024)
        .Clamp();
constinit CVar<int32> RpcMaxLargeBytesVar =
    cvar::Var("net.rpc.max_large_bytes", static_cast<int32>(Defaults.rpc.maxLargeBytes))
        .Help("Bytes of arguments that one reliable RPC call may have. A call that does not fit in "
              "a packet is sent as a message of its own. It may also use no more than half of "
              "net.rpc.max_pending_bytes. 0 sends only the calls that fit in a packet.")
        .Range(0, static_cast<int32>(NetRpcMaxLargeBytes))
        .Clamp();
constinit CVar<int32> RpcUnreliableLifeVar =
    cvar::Var("net.rpc.unreliable_life_ms", static_cast<int32>(Defaults.rpc.unreliableLifeMs))
        .Help("Milliseconds that an unreliable RPC call waits for room in a packet before it is "
              "dropped. The first try is always made.")
        .Range(0, 60'000)
        .Clamp();
constinit CVar<double> ClockMarginVar =
    cvar::Var("net.clock.margin", Defaults.ticks.margin)
        .Help("Ticks the input of a client should wait on the server before it is used. Raise it "
              "when inputs arrive late although the connection is steady; every tick adds delay.")
        .Range(0.0, 6.0)
        .Clamp();
constinit CVar<double> ClockMaxSpeedupVar =
    cvar::Var("net.clock.max_speedup", Defaults.ticks.maxSpeedup)
        .Help("How much faster a client may run its fixed steps while its input arrives late. "
              "0.05 is 5%.")
        .Range(0.0, 0.1)
        .Clamp();
constinit CVar<double> ClockMaxSlowdownVar =
    cvar::Var("net.clock.max_slowdown", Defaults.ticks.maxSlowdown)
        .Help("How much slower a client may run its fixed steps while its input arrives earlier "
              "than it needs to. 0.01 is 1%.")
        .Range(0.0, 0.1)
        .Clamp();
constinit CVar<int32> ClockJumpTicksVar =
    cvar::Var("net.clock.jump_ticks", static_cast<int32>(Defaults.ticks.jumpTicks))
        .Help("A client whose input stays more than this many ticks late jumps ahead instead of "
              "running faster.")
        .Range(1, 64)
        .Clamp();
constinit CVar<int32> ClockWindowVar =
    cvar::Var("net.clock.window_ms", static_cast<int32>(Defaults.ticks.windowMs))
        .Help("Milliseconds over which a server takes the smallest margin of the input of a "
              "client. Use the same value on both sides. Applies to worlds opened afterwards.")
        .Range(50, 2'000)
        .Clamp();
constinit CVar<int32> ClockIntervalVar =
    cvar::Var("net.clock.interval_ms", static_cast<int32>(Defaults.ticks.intervalMs))
        .Help("Milliseconds between the clock messages a server sends to every client.")
        .Range(0, 1'000)
        .Clamp();
constinit CVar<int32> InputRedundancyVar =
    cvar::Var("net.input.redundancy", static_cast<int32>(Defaults.ticks.redundancy))
        .Help("Earlier inputs a client sends again with every new one until it knows they "
              "arrived. Doubled while more than 2% of the packets are lost.")
        .Range(0, 15)
        .Clamp();
constinit CVar<int32> InputMaxRepeatVar =
    cvar::Var("net.input.max_repeat", static_cast<int32>(Defaults.ticks.maxRepeat))
        .Help("Ticks for which a server repeats the last input of a client while newer ones are "
              "missing. After that the objects the client controls run without input.")
        .Range(0, NetInputGroup::MostRepeat)
        .Clamp();
constinit CVar<int32> PredictMaxResimVar =
    cvar::Var("net.predict.max_resim_ticks", static_cast<int32>(Defaults.prediction.maxResimTicks))
        .Help("Most ticks a client runs again to correct a wrong prediction. When more are "
              "needed it goes on from the state of the server instead.")
        .Range(0, NetPredictionPlan::MostResimTicks)
        .Clamp();
constinit CVar<int32> PredictBudgetVar =
    cvar::Var("net.predict.budget_ms", static_cast<int32>(Defaults.prediction.budgetMs))
        .Help("Milliseconds a correction may take. When one takes longer, the client skips the "
              "check of the next states in proportion, at most 4. 0 never skips.")
        .Range(0, 1'000)
        .Clamp();
constinit CVar<int32> PredictSmoothHalfLifeVar =
    cvar::Var("net.predict.smooth_half_life_ms",
              static_cast<int32>(Defaults.prediction.smoothHalfLifeMs))
        .Help("Milliseconds in which half of the distance between what is drawn and a corrected "
              "prediction goes away. 0 draws the corrected place at once.")
        .Range(0, 1'000)
        .Clamp();
constinit CVar<int32> InterpMinDelayVar =
    cvar::Var("net.interp.min_delay_ms", static_cast<int32>(Defaults.interpolation.minDelayMs))
        .Help("Least milliseconds by which a client shows what it does not control behind the "
              "server. 0 uses twice the time between two sends of the server.")
        .Range(0, 1'000)
        .Clamp();
constinit CVar<int32> InterpMaxDelayVar =
    cvar::Var("net.interp.max_delay_ms", static_cast<int32>(Defaults.interpolation.maxDelayMs))
        .Help("Most milliseconds by which a client shows what it does not control behind the "
              "server. The delay grows up to this while packets arrive unevenly. 0 turns "
              "interpolation off and shows every received place at once.")
        .Range(0, 1'000)
        .Clamp();
constinit CVar<int32> InterpExtrapolateVar =
    cvar::Var("net.interp.max_extrapolate_ms",
              static_cast<int32>(Defaults.interpolation.maxExtrapolateMs))
        .Help("Milliseconds for which an object goes on with its last velocity when no newer "
              "place has arrived. 0 stops it at the last place.")
        .Range(0, 500)
        .Clamp();
constinit CVar<double> PredictTeleportVar =
    cvar::Var("net.predict.teleport_distance", Defaults.prediction.teleportDistance)
        .Help("Centimeters. A correction that moves an object farther than this, and farther than "
              "it travels in a quarter of a second, is drawn at once.")
        .Range(0.0, 1'000'000.0)
        .Clamp();
constinit CVar<double> InterestCellSizeVar =
    cvar::Var("net.interest.cell_size", Defaults.interest.cellSize)
        .Help("Size in centimeters of the grid cells a server sorts replicated actors into. A "
              "little more than the usual cull distance is best. It changes only the cost, not "
              "who receives what.")
        .Range(1'000.0, 1'000'000.0)
        .Clamp();
constinit CVar<int32> InterestRefineVar =
    cvar::Var("net.interest.refine_ms", static_cast<int32>(Defaults.interest.refineMs))
        .Help("Milliseconds between two full checks of which actors are near a player. Fast moves "
              "and new actors are checked every send pass. 0 checks everything every pass.")
        .Range(0, 1'000)
        .Clamp();
constinit CVar<int32> InterestLeaveDelayVar =
    cvar::Var("net.interest.leave_delay_ms", static_cast<int32>(Defaults.interest.leaveDelayMs))
        .Help("Milliseconds an actor stays on a client after it is no longer near. It keeps an "
              "actor at the edge from being created again and again.")
        .Range(0, 30'000)
        .Clamp();
constinit CVar<int32> InterestCellWaitVar =
    cvar::Var("net.interest.cell_wait_ms", static_cast<int32>(Defaults.interest.cellWaitMs))
        .Help("Milliseconds an actor that requires a loaded cell stays on a client while the "
              "client loads a cell that the server has just added. 0 hides the actor until the "
              "cell is loaded.")
        .Range(0, 600'000)
        .Clamp();
constinit CVar<double> LodNearVar =
    cvar::Var("net.lod.near", Defaults.send.nearShare)
        .Help("Share of its cull distance up to which an actor is sent every "
              "net.lod.near_interval ticks. 1 sends every actor that often.")
        .Range(0.0, 1.0)
        .Clamp();
constinit CVar<double> LodMidVar =
    cvar::Var("net.lod.mid", Defaults.send.midShare)
        .Help(
            "Share of its cull distance up to which an actor is sent every net.lod.mid_interval "
            "ticks. Farther ones are sent every net.lod.far_interval ticks. Has no effect when it "
            "is not above net.lod.near.")
        .Range(0.0, 1.0)
        .Clamp();
constinit CVar<int32> LodNearIntervalVar =
    cvar::Var("net.lod.near_interval", static_cast<int32>(Defaults.send.intervals[0]))
        .Help("Server ticks between two updates of an actor that is near a player, or that every "
              "client receives at any distance.")
        .Range(1, 255)
        .Clamp();
constinit CVar<int32> LodMidIntervalVar =
    cvar::Var("net.lod.mid_interval", static_cast<int32>(Defaults.send.intervals[1]))
        .Help("Server ticks between two updates of an actor at a middle distance.")
        .Range(1, 255)
        .Clamp();
constinit CVar<int32> LodFarIntervalVar =
    cvar::Var("net.lod.far_interval", static_cast<int32>(Defaults.send.intervals[2]))
        .Help("Server ticks between two updates of an actor that is far from a player.")
        .Range(1, 255)
        .Clamp();
constinit CVar<double> PriorityCreateBoostVar =
    cvar::Var("net.priority.create_boost", Defaults.send.createBoost)
        .Help("How much earlier an actor that a client does not have yet is sent when the "
              "bandwidth runs out. 1 treats it like the others.")
        .Range(0.01, 100.0)
        .Clamp();
constinit CVar<double> PriorityRpcBoostVar =
    cvar::Var("net.priority.rpc_boost", Defaults.send.rpcBoost)
        .Help("How much earlier an actor with a reliable RPC is sent when the bandwidth runs out. "
              "1 treats it like the others.")
        .Range(0.01, 100.0)
        .Clamp();
constinit CVar<int32> PriorityStarveVar =
    cvar::Var("net.priority.starve_ticks", static_cast<int32>(Defaults.send.starvePasses))
        .Help("Server ticks after which an actor that waits to be sent moves ahead quickly. "
              "net.priority.starved counts the actors that waited longer.")
        .Range(1, 10'000)
        .Clamp();
constinit CVar<bool> DeltaEnabledVar =
    cvar::Var("net.delta.enabled", Defaults.send.leavesOutKnownMembers)
        .Help("Leave the members of NetDelta fields that a client already has out of its updates. "
              "Turn it off to compare the sent bytes.");
constinit CVar<bool> RecordGuardsVar =
    cvar::Var("net.debug.record_guards", false)
        .Help("Mark the length of every replicated record so that a serializer that reads less or "
              "more than it wrote is found at that record. The server decides for its clients. "
              "Applies to servers started afterwards.")
        .Cheat();
constinit CVar<int32> ChecksumVar =
    cvar::Var("net.debug.checksum", 0)
        .Help("Send a sum of the state with one of this many records; a client whose state "
              "differs reports it and asks for the object again. 0 turns it off. The server "
              "decides for its clients. Applies to servers started afterwards.")
        .Range(0, 65'535)
        .Clamp()
        .Cheat();
constinit CVar<int32> VerifyDirtyVar =
    cvar::Var("net.debug.verify_dirty", 0)
        .Help("Compare one of this many replicated objects with its sent state every send pass, "
              "and report fields written without being marked. 0 turns it off.")
        .Range(0, 65'535)
        .Clamp()
        .Cheat();
constinit CVar<bool> WarnClientWriteVar =
    cvar::Var("net.debug.warn_client_write", false)
        .Help("Warn where the code of a client writes a field that the server replicates. The "
              "value stays wrong until it changes on the server. Applies to worlds opened "
              "afterwards.")
        .Cheat();
constinit CVar<bool> LogApplyVar =
    cvar::Var("net.debug.log_apply", false)
        .Help("Log every step a client takes to apply received state: objects created, fields "
              "written, notifications sent.")
        .Cheat();
constinit CVar<bool> FieldStatsVar =
    cvar::Var("net.stats.fields", false)
        .Help("Measure how many bits a server sends for every object and field. net.top shows "
              "them.");
constinit CVar<bool> SendParallelVar =
    cvar::Var("net.send.parallel", Defaults.sendParallel)
        .Help("Let a server share the work of every connection with the worker threads of the "
              "engine. What it sends is the same either way, so turn it off to find out whether a "
              "problem comes from the threads.");

} // namespace

Result<void> RegisterNetGameSettings(config::ConfigContext& context) noexcept {
    auto registered = context.Register(
        ServerPortVar, AllowUnverifiedPlayersVar, TrustAnyKeyVar, ServerNameVar, PlayerNameVar,
        ConnectVar, StartTimeoutVar, ServerStartTimeoutVar, OverlayVar, MaxObjectsVar, MaxGroupsVar,
        MaxTokensVar, SkipUntouchedVar, MaxNewNamesVar, AssetWaitWarnVar, DeltaEnabledVar,
        RecordGuardsVar, ChecksumVar, VerifyDirtyVar, WarnClientWriteVar, LogApplyVar,
        FieldStatsVar);
    if (registered) {
        registered = context.Register(RpcRateVar, RpcBurstVar, RpcMaxPerSecondVar, RpcMaxBytesVar,
                                      RpcFloodFactorVar, RpcMaxPendingBytesVar, RpcMaxLargeBytesVar,
                                      RpcUnreliableLifeVar, InterestCellSizeVar, InterestRefineVar,
                                      InterestLeaveDelayVar, InterestCellWaitVar);
    }

    if (registered) {
        registered = context.Register(LodNearVar, LodMidVar, LodNearIntervalVar, LodMidIntervalVar,
                                      LodFarIntervalVar, PriorityCreateBoostVar,
                                      PriorityRpcBoostVar, PriorityStarveVar, SendParallelVar);
    }

    if (registered) {
        registered = context.Register(
            ClockMarginVar, ClockMaxSpeedupVar, ClockMaxSlowdownVar, ClockJumpTicksVar,
            ClockWindowVar, ClockIntervalVar, InputRedundancyVar, InputMaxRepeatVar,
            PredictMaxResimVar, PredictBudgetVar, PredictSmoothHalfLifeVar, PredictTeleportVar);
    }

    if (registered) {
        registered = context.Register(InterpMinDelayVar, InterpMaxDelayVar, InterpExtrapolateVar);
    }

    if (!registered) {
        return registered;
    }

#if !ROCKS_BUILD_RELEASE
    if (auto development = context.Register(SkipContentCheckVar, LogRpcVar); !development) {
        return development;
    }
#endif

#if ROCKS_WITH_NET_BOTS
    if (auto bots = context.Register(BotsCountVar); !bots) {
        return bots;
    }
#endif

    return net_game_detail::RegisterCommands(context);
}

uint16 NetServerPortSetting() noexcept {
    return static_cast<uint16>(ServerPortVar.Get());
}

bool NetAllowUnverifiedPlayersSetting() noexcept {
    return AllowUnverifiedPlayersVar.Get();
}

uint32 NetServerBotsSetting() noexcept {
#if ROCKS_WITH_NET_BOTS
    return static_cast<uint32>(BotsCountVar.Get());
#else
    return 0;
#endif
}

StringView NetServerNameSetting() noexcept {
    return ServerNameVar.Get();
}

StringView NetPlayerNameSetting() noexcept {
    return PlayerNameVar.Get();
}

StringView NetConnectSetting() noexcept {
    return ConnectVar.Get();
}

uint32 NetStartTimeoutSetting() noexcept {
    return static_cast<uint32>(StartTimeoutVar.Get());
}

uint32 NetServerStartTimeoutSetting() noexcept {
    return static_cast<uint32>(ServerStartTimeoutVar.Get());
}

uint32 NetOverlaySetting() noexcept {
    return static_cast<uint32>(OverlayVar.Get());
}

bool NetTrustAnyKeySetting() noexcept {
    return TrustAnyKeyVar.Get();
}

bool NetSkipContentCheckSetting() noexcept {
#if ROCKS_BUILD_RELEASE
    return false;
#else
    return SkipContentCheckVar.Get();
#endif
}

NetReplicationSettings NetReplicationSetting() noexcept {
    // 모든 값은 Range가 0 이상으로 묶는다.
    NetReplicationSettings settings;
    settings.recordGuards = RecordGuardsVar.Get();
    settings.checksumInterval = static_cast<uint32>(ChecksumVar.Get());
    settings.verifyDirty = static_cast<uint32>(VerifyDirtyVar.Get());
    settings.warnClientWrites = WarnClientWriteVar.Get();
    settings.logApply = LogApplyVar.Get();
#if !ROCKS_BUILD_RELEASE
    settings.logRpc = LogRpcVar.Get();
#endif
    settings.fieldStats = FieldStatsVar.Get();
    settings.sendParallel = SendParallelVar.Get();
    settings.maxObjects = static_cast<uint32>(MaxObjectsVar.Get());
    settings.maxGroups = static_cast<uint32>(MaxGroupsVar.Get());
    settings.maxTokens = static_cast<uint32>(MaxTokensVar.Get());
    settings.skipUntouched = SkipUntouchedVar.Get();
    settings.maxNewNames = static_cast<uint32>(MaxNewNamesVar.Get());
    settings.assetWaitWarnMs = static_cast<uint32>(AssetWaitWarnVar.Get());
    settings.interest.cellSize = InterestCellSizeVar.Get();
    settings.interest.refineMs = static_cast<uint32>(InterestRefineVar.Get());
    settings.interest.leaveDelayMs = static_cast<uint32>(InterestLeaveDelayVar.Get());
    settings.interest.cellWaitMs = static_cast<uint32>(InterestCellWaitVar.Get());
    settings.send.nearShare = LodNearVar.Get();
    settings.send.midShare = LodMidVar.Get();
    settings.send.intervals[0] = static_cast<uint8>(LodNearIntervalVar.Get());
    settings.send.intervals[1] = static_cast<uint8>(LodMidIntervalVar.Get());
    settings.send.intervals[2] = static_cast<uint8>(LodFarIntervalVar.Get());
    settings.send.createBoost = PriorityCreateBoostVar.Get();
    settings.send.rpcBoost = PriorityRpcBoostVar.Get();
    settings.send.starvePasses = static_cast<uint32>(PriorityStarveVar.Get());
    settings.send.leavesOutKnownMembers = DeltaEnabledVar.Get();
    settings.rpc.defaultRate = RpcRateVar.Get();
    settings.rpc.defaultBurst = static_cast<uint32>(RpcBurstVar.Get());
    settings.rpc.maxPerSecond = RpcMaxPerSecondVar.Get();
    settings.rpc.maxBytesPerSecond = RpcMaxBytesVar.Get();
    settings.rpc.floodFactor = RpcFloodFactorVar.Get();
    settings.rpc.maxPendingBytes = static_cast<uint32>(RpcMaxPendingBytesVar.Get());
    settings.rpc.maxLargeBytes = static_cast<uint32>(RpcMaxLargeBytesVar.Get());
    settings.rpc.unreliableLifeMs = static_cast<uint32>(RpcUnreliableLifeVar.Get());
    settings.ticks.margin = ClockMarginVar.Get();
    settings.ticks.maxSpeedup = ClockMaxSpeedupVar.Get();
    settings.ticks.maxSlowdown = ClockMaxSlowdownVar.Get();
    settings.ticks.jumpTicks = static_cast<uint32>(ClockJumpTicksVar.Get());
    settings.ticks.windowMs = static_cast<uint32>(ClockWindowVar.Get());
    settings.ticks.intervalMs = static_cast<uint32>(ClockIntervalVar.Get());
    settings.ticks.redundancy = static_cast<uint32>(InputRedundancyVar.Get());
    settings.ticks.maxRepeat = static_cast<uint32>(InputMaxRepeatVar.Get());
    settings.prediction.maxResimTicks = static_cast<uint32>(PredictMaxResimVar.Get());
    settings.prediction.budgetMs = static_cast<uint32>(PredictBudgetVar.Get());
    settings.prediction.smoothHalfLifeMs = static_cast<uint32>(PredictSmoothHalfLifeVar.Get());
    settings.prediction.teleportDistance = PredictTeleportVar.Get();
    settings.interpolation.minDelayMs = static_cast<uint32>(InterpMinDelayVar.Get());
    settings.interpolation.maxDelayMs = static_cast<uint32>(InterpMaxDelayVar.Get());
    settings.interpolation.maxExtrapolateMs = static_cast<uint32>(InterpExtrapolateVar.Get());
    return settings;
}

} // namespace rocks::net
