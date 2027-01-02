#include "NetClientHost.h"

#include "NetConnectionSender.h"
#include "NetGameLog.h"
#include "NetHostShared.h"
#include "NetJoinOptions.h"
#include "NetReplicatedTypes.h"
#include "NetRosterText.h"
#include "NetSchemaCompare.h"
#include "NetWorldReceiver.h"

#include <Base/Compiler.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Engine/Engine.h>
#include <Gameplay/GameInstance.h>
#include <Gameplay/GameplayWorldSubsystem.h>
#include <Gameplay/PlayerController.generated.h>
#include <Gameplay/PlayerController.h>
#include <NetGame/NetGameStats.h>
#include <NetReplication/NetInputReferences.h>
#include <NetReplication/NetReplicationMessages.h>
#include <NetReplication/NetRpc.h>
#include <NetSession/NetSessionSettings.h>
#include <NetTransport/NetTransportSettings.h>
#include <Platform/Clock.h>
#include <World/World.h>
#include <World/WorldSettingsValues.h>

namespace rocks::net {

NetClientHost::NetClientHost(NetHostShared& shared) noexcept : shared_(shared) {
}

NetClientHost::~NetClientHost() noexcept {
    ReleaseSession();
}

Result<void> NetClientHost::TryStart(const NetConnectDesc& desc) noexcept {
    using Started = Result<void>;
    if ((desc.host.IsEmpty() && !desc.address.IsValid()) ||
        (!desc.token.IsEmpty() && !desc.password.IsEmpty())) {
        return Started::Failure(ErrorCode::InvalidArgument);
    }

    for (const NetSessionOption& option : desc.options.View()) {
        if (!IsNetJoinOption(option)) {
            return Started::Failure(ErrorCode::InvalidArgument);
        }
    }

    if (desc.serverKey.id.IsNil() && !shared_.TrustsAnyKey()) {
        Log::Error(LogNetGame, "Connecting without the public key of the server needs "
                               "net.dev.trust_any_key");
        return Started::Failure(ErrorCode::PermissionDenied);
    }

    if (auto hashed = schema_.TryBuild(shared_.engine->Objects()); !hashed) {
        return hashed;
    }

    NetJoinRequest request;
    request.buildId = shared_.desc.buildId;
    request.playerName = desc.playerName;
    request.schemaHash = schema_.Hash();
    request.contentHash = shared_.ContentHash();
    request.content = shared_.ContentSummary();
    request.token = desc.token;
    request.options = desc.options;
    request.rate = desc.rate;
    request.platform = NetLocalPlatform();
    uint8 buffer[NetMaxSessionMessageBytes];
    auto written = TryWriteJoinRequest(request, Span<uint8>(buffer));
    if (!written) {
        return Started::Failure(written.Error());
    }

    auto stored = request_.TryAppend(Span<const uint8>(buffer, written.Value()));
    if (stored && !desc.password.IsEmpty()) {
        stored = password_.TryAssign(desc.password);
    }

    if (!stored) {
        return stored;
    }

    serverKey_ = desc.serverKey;
    auto parsed = desc.address.IsValid() ? Result<NetAddress>::Success(desc.address)
                                         : NetAddress::TryParse(desc.host, NetDefaultGamePort);
    if (parsed) {
        addresses_[0] = parsed.Value();
        addressCount_ = 1;
        StartAskingKey();
        // 바로 드러난 실패는 알림이 아니라 여기서 준다.
        return IsDone() ? Started::Failure(end_.error) : Started::Success();
    }

    auto target = TrySplitNetTarget(desc.host, NetDefaultGamePort);
    if (!target) {
        return Started::Failure(target.Error());
    }

    auto job = NetClientJob::TryResolve(target.Value());
    if (!job) {
        return Started::Failure(job.Error());
    }

    job_ = Move(job.Value());
    return Started::Success();
}

void NetClientHost::Tick(GameInstance& game) noexcept {
    switch (phase_) {
    case Phase::Resolving:
        UpdateResolving();
        break;
    case Phase::AskingKey:
        UpdateAskingKey();
        break;
    case Phase::DerivingSecret:
        UpdateDerivingSecret();
        break;
    case Phase::InSession:
        UpdateSession(game);
        break;
    case Phase::Done:
        break;
    }
}

void NetClientHost::UpdateResolving() noexcept {
    if (!job_->IsDone()) {
        return;
    }

    auto addresses = job_->Addresses();
    if (addresses) {
        for (const NetAddress& address : addresses.Value()) {
            addresses_[addressCount_++] = address;
        }
    }

    job_.Reset();
    if (addressCount_ == 0) {
        Fail(addresses ? ErrorCode::NotFound : addresses.Error(),
             "The address of the server could not be found");
        return;
    }

    StartAskingKey();
}

void NetClientHost::StartAskingKey() noexcept {
    if (!serverKey_.id.IsNil()) {
        StartAttempt();
        return;
    }

    NetServerBrowserDesc desc;
    if (shared_.settings != nullptr) {
        ApplyNetServerBrowserSettings(desc);
    }

    desc.memoryNetwork = shared_.desc.memoryNetwork;
    auto browser = UniquePtr<NetServerBrowser>::TryMake(NetAllocator());
    auto ready = browser ? browser.Value()->TryInitialize(desc, *this)
                         : Result<void>::Failure(browser.Error());
    if (!ready) {
        Fail(ready.Error(), "The server could not be asked for its public key");
        return;
    }

    browser_ = Move(browser.Value());
    phase_ = Phase::AskingKey;
    ErrorCode error = ErrorCode::IoError;
    for (uint32 index = 0; index < addressCount_; ++index) {
        // 이 기기에 없는 주소 체계는 건너뛴다.
        if (auto query = browser_->TryQuery(addresses_[index]); query) {
            ++pendingQueries_;
        } else {
            error = query.Error();
        }
    }

    if (pendingQueries_ == 0) {
        Fail(error, "The server could not be asked for its public key");
    }
}

void NetClientHost::OnServerFound(uint32, const NetFoundServer& server) noexcept {
    if (serverKey_.id.IsNil()) {
        serverKey_ = server.status.publicKey;
        // 답한 곳으로 붙는다.
        addresses_[0] = server.address;
        addressCount_ = 1;
    }
}

void NetClientHost::OnQueryFinished(uint32, uint32) noexcept {
    --pendingQueries_;
}

void NetClientHost::UpdateAskingKey() noexcept {
    auto updated = browser_->Update();
    if (!serverKey_.id.IsNil()) {
        browser_.Reset();
        StartAttempt();
    } else if (!updated || pendingQueries_ == 0) {
        Fail(updated ? ErrorCode::IoError : updated.Error(), "The server did not answer");
    }
}

void NetClientHost::StartAttempt() noexcept {
    if (password_.IsEmpty()) {
        StartSession({});
        return;
    }

    // 시도할 때마다 만든다. 다음 주소로 넘어가는 일은 드물다.
    auto job = NetClientJob::TryDerive(password_.View(), serverKey_.id);
    if (!job) {
        Fail(job.Error(), "The password could not be prepared");
        return;
    }

    job_ = Move(job.Value());
    phase_ = Phase::DerivingSecret;
}

void NetClientHost::UpdateDerivingSecret() noexcept {
    if (!job_->IsDone()) {
        return;
    }

    auto secret = job_->TakeSecret();
    job_.Reset();
    auto shared = secret ? SharedPtr<NetSharedSecret>::TryMake(NetAllocator(), Move(secret.Value()))
                         : Result<SharedPtr<NetSharedSecret>>::Failure(secret.Error());
    if (!shared) {
        Fail(shared.Error(), "The password could not be prepared");
        return;
    }

    StartSession(Move(shared.Value()));
}

void NetClientHost::StartSession(SharedPtr<const NetSharedSecret> secret) noexcept {
    phase_ = Phase::InSession;
    auto started = TryStartSession(Move(secret));
    if (started) {
        Log::Info(LogNetGame, "Connecting to {Address}", addresses_[address_]);
        return;
    }

    Log::Warning(LogNetGame, "Cannot connect to {Address}: {Error}", addresses_[address_],
                 ErrorCodeName(started.Error()));
    ReleaseSession();
    if (address_ + 1 < addressCount_) {
        // 다음 Tick이 다음 주소로 넘어간다.
        sessionClosed_ = true;
        retries_ = true;
        return;
    }

    Fail(started.Error(), "The connection could not be started");
}

Result<void> NetClientHost::TryStartSession(SharedPtr<const NetSharedSecret> secret) noexcept {
    // 통계의 자리는 끝점을 만들 때 정해진다.
    if (auto registered = TryRegisterNetGameStats(); !registered) {
        return registered;
    }

    NetSessionClientDesc desc;
    if (shared_.settings != nullptr) {
        ApplyNetTransportSettings(desc.endpoint);
    }

    desc.endpoint.stats.role = NetStatRole::Client;
    desc.endpoint.socket.memoryNetwork = shared_.desc.memoryNetwork;
    desc.address = addresses_[address_];
    desc.serverPublicKey = serverKey_;
    desc.secret = Move(secret);
    if (!ReadJoinRequest(request_.View(), desc.request)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto session = UniquePtr<NetSessionClient>::TryMake(NetAllocator());
    if (!session) {
        return Result<void>::Failure(session.Error());
    }

    session_ = Move(session.Value());
    auto started = session_->TryConnect(Move(desc), *this);
    if (!started) {
        return started;
    }

    return shared_.diagnostics.TryAdd("client", session_->Endpoint());
}

void NetClientHost::ReleaseSession() noexcept {
    if (session_) {
        // 통계가 세션의 것이다. World는 남을 수 있고, 거기서 부른 RPC는 Registry가 버린다.
        calls_.Reset();
        ForwardCheats(false);
        shared_.diagnostics.Remove(session_->Endpoint());
        session_.Reset();
    }
}

void NetClientHost::UpdateSession(GameInstance& game) noexcept {
    if (sessionClosed_) {
        // 세션은 제 콜백 안에서 없앨 수 없어 여기서 정리한다.
        ReleaseSession();
        if (!retries_) {
            phase_ = Phase::Done;
            return;
        }

        ++address_;
        sessionClosed_ = false;
        retries_ = false;
        StartAttempt();
        return;
    }

    if (world_ != nullptr) {
        auto* gameplay = world_->GetSubsystem<GameplayWorldSubsystem>();
        if (!closing_ && gameplay != nullptr &&
            gameplay->ReplicatedBeginPlay() == ReplicatedBeginPlayState::Failed) {
            CloseSession(NetCloseReason::InternalError, "The world could not start");
        }

        UpdateStart(game);
        return;
    }

    Receive();
    if (accepted_ && !triedWorld_ && !closing_ && !sessionClosed_) {
        OpenSessionWorld(game);
    }

    // World에 붙었으면 그 World의 NetSend가 보낸다.
    if (world_ == nullptr) {
        Send();
    }
}

void NetClientHost::UpdateStart(GameInstance& game) noexcept {
    if (closing_ || !session_ || receiver_ == nullptr) {
        return;
    }

    const uint32 timeoutMs = shared_.StartTimeoutMs();
    // hook이 접속을 끝내거나 World를 없앨 수 있다. 그 뒤로는 멤버를 다시 본다.
    const NetEndpoint& endpoint = session_->Endpoint();
    switch (
        start_.Update(game, *world_, *receiver_, endpoint.NowNs(), endpoint.Watched(), timeoutMs)) {
    case NetStartResult::Waiting:
    case NetStartResult::Started:
    case NetStartResult::Running:
        break;
    case NetStartResult::NoLocalPlayer:
        if (!closing_) {
            Log::Error(LogNetGame, "This game has no local player to link to the player of the "
                                   "server");
            CloseSession(NetCloseReason::InternalError, "This game has no local player");
        }

        break;
    case NetStartResult::TimedOut: {
        if (closing_ || world_ == nullptr || receiver_ == nullptr) {
            break;
        }

        StringBuilder<256> text(NetAllocator());
        (void)start_.DescribeWait(*world_, *receiver_, text);
        Log::Error(LogNetGame, "The player did not start in {Ms} ms; still waiting for {What}",
                   timeoutMs, text.View());
        CloseSession(NetCloseReason::StartTimeout, "The game could not start in time");
        break;
    }
    }
}

Result<void> NetClientHost::DescribeStart(StringBuilderBase& out) const noexcept {
    if (world_ == nullptr || receiver_ == nullptr) {
        return Result<void>::Success();
    }

    if (start_.HasStarted()) {
        out.Append(start_.HasLostController()
                       ? "  the player controller is gone; waits for a new one\n"
                       : "");
        return out.Status();
    }

    out.Append("  not started yet; waits for ");
    (void)start_.DescribeWait(*world_, *receiver_, out);
    out.Append("\n");
    return out.Status();
}

bool NetClientHost::CloseWithoutEssential() noexcept {
    const char* missing = nullptr;
    switch (receiver_->FailedEssential()) {
    case NetWorldReceiver::Essential::None:
        return false;
    case NetWorldReceiver::Essential::GameState:
        missing = "game state";
        break;
    case NetWorldReceiver::Essential::PlayerController:
        missing = "player controller";
        break;
    case NetWorldReceiver::Essential::PlayerState:
        missing = "player state";
        break;
    }

    Log::Error(LogNetGame, "The {What} of the server could not be created; leaving the server",
               StringView(missing));
    CloseSession(NetCloseReason::InternalError,
                 "This game could not create what the server needs to let it play");
    return true;
}

void NetClientHost::Receive() noexcept {
    if (receiver_ != nullptr) {
        const NetReplicationSettings settings = shared_.Replication();
        receiver_->SetApplyLog(settings.logApply);
        receiver_->SetAssetWaitWarn(settings.assetWaitWarnMs);
    }

    if (session_ && !sessionClosed_) {
        auto received = session_->Receive(tick_);
        handshakeDone_ = handshakeDone_ || session_->State() == NetSessionClientState::Joining;
        if (!received) {
            HandleSocketFailure(received.Error());
        }
    }

    StartTicks();
}

void NetClientHost::StartTicks() noexcept {
    if (!ticks_ || ticks_->HasStarted()) {
        return;
    }

    // 이 frame의 스텝은 이미 정해졌다(없다). 다음 frame부터 쌓인다.
    const NetConnection* connection = session_->Connection();
    if (mayPlay_ && connection != nullptr && ticks_->CanStart()) {
        ticks_->Start(connection->Rtt().SmoothedNs(), connection->Rtt().VariationNs(),
                      world_->Clock().FixedStepCount(), session_->Endpoint().NowNs());
        world_->Clock().SetFixedAccumulationHeld(false);
    }

    tick_ = ticks_->CanStart() ? ticks_->NewestServerTick() : tick_;
}

void NetClientHost::UpdateTicks() noexcept {
    // 보내는 동안 닫혔으면 이미 놓았다.
    if (!ticks_) {
        return;
    }

    GameClock& clock = world_->Clock();
    NetConnection* const connection = session_->Connection();
    const NetClientTickState state = ticks_->Update(
        connection != nullptr ? connection->Rtt().SmoothedNs() : 0,
        connection != nullptr ? connection->Rtt().VariationNs() : 0, session_->Endpoint().NowNs());
    clock.SetFixedAccumulationHeld(state.held);
    clock.SetNetPaused(state.paused);
    // 둘 다 범위를 확인한 값이다.
    (void)clock.SetFixedAccumulationScale(state.scale);
    (void)clock.SetTimeScale(state.timeScale);
    if (connection != nullptr) {
        NetStatBlock& stats = connection->Stats();
        const NetClientTickCounts& counts = ticks_->Counts();
        stats.Set(StatClockMargin, ticks_->ExpectedMargin());
        stats.Set(StatClockScale, state.held ? 0.0 : state.scale);
        stats.Add(StatClockJumps, counts.jumps - countedTicks_.jumps);
        stats.Add(StatClockJumpedTicks, counts.jumpedTicks - countedTicks_.jumpedTicks);
        stats.Add(StatClockRestarts, counts.restarts - countedTicks_.restarts);
        stats.Add(StatClockHolds, counts.holds - countedTicks_.holds);
        countedTicks_ = counts;
        const NetPredictionCounts& predicted = prediction_->Counts();
        stats.Add(StatPredictMatched, predicted.matched - countedPrediction_.matched);
        stats.Add(StatPredictCorrections, predicted.corrections - countedPrediction_.corrections);
        stats.Add(StatPredictResimTicks, predicted.resimTicks - countedPrediction_.resimTicks);
        stats.Add(StatPredictSnaps, predicted.snaps - countedPrediction_.snaps);
        stats.Add(StatPredictSkipped, predicted.skipped - countedPrediction_.skipped);
        stats.Add(StatPredictIncomplete, predicted.incomplete - countedPrediction_.incomplete);
        countedPrediction_ = predicted;
    }
}

void NetClientHost::ReleaseTicks() noexcept {
    if (!ticks_) {
        return;
    }

    DriveSteps(false);
    ticks_.Reset();
    if (prediction_ && receiver_ != nullptr) {
        prediction_->Stop(receiver_->PredictedReplication());
    }

    if (world_ != nullptr) {
        world_->Clock().SetFixedAccumulationHeld(false);
        world_->Clock().SetNetPaused(false);
        (void)world_->Clock().SetFixedAccumulationScale(1.0);
        (void)world_->Clock().SetTimeScale(1.0);
    }
}

void NetClientHost::DriveSteps(bool enabled) noexcept {
    if (world_ == nullptr || world_->State() == WorldState::Destroyed) {
        return;
    }

    if (auto* steps = world_->GetSubsystem<NetStepSubsystem>()) {
        steps->SetDriver(enabled ? this : nullptr);
    }
}

template <class Function>
void NetClientHost::WithPrediction(NetStepSubsystem& steps, Function&& function) noexcept {
    NetInputClientReferences references(receiver_->Replication(), world_->Objects(),
                                        world_->Access());
    NetClientPrediction::Scene scene{.world = *world_,
                                     .steps = steps,
                                     .replication = receiver_->PredictedReplication(),
                                     .references = references,
                                     .stepSeconds = stepSeconds_,
                                     .stats = Stats(),
                                     .receiver = receiver_};
    function(scene);
}

void NetClientHost::RunStep(NetStepSubsystem& steps, const TickContext& context) noexcept {
    const NetTick tick = ticks_->TickAt(context.fixedStepIndex + 1);
    stepSeconds_ = context.deltaSeconds;
    if (ticks_->HasStarted()) {
        // 스텝이 접속을 끊으면 ticks_가 사라진다.
        const NetControlLayout layout = ticks_->Layout();
        WithPrediction(steps, [&](NetClientPrediction::Scene& scene) noexcept {
            const NetPredictionSettings settings = shared_.Replication().prediction;
            prediction_->SetSettings(settings);
            steps.SetViewSettings({.halfLifeMs = settings.smoothHalfLifeMs,
                                   .teleportDistance = settings.teleportDistance});
            prediction_->RunStep(scene, layout, receiver_->Types().Table(), tick, *inputs_);
        });
    }

    NetStepContext step{.tick = tick.value,
                        .deltaSeconds = static_cast<float>(context.deltaSeconds),
                        .stepTimeSeconds = static_cast<double>(tick.value) * context.deltaSeconds};
    // 이쪽에만 있는 것이다.
    step.flags = NetStepFlags::Authority | NetStepFlags::FirstRun | NetStepFlags::InputReal;
    steps.StepRest(step);
}

void NetClientHost::EndStep(NetStepSubsystem& steps, const TickContext&) noexcept {
    if (ticks_ && ticks_->HasStarted()) {
        WithPrediction(steps, [&](NetClientPrediction::Scene& scene) noexcept {
            prediction_->EndStep(scene);
        });
    }
}

void NetClientHost::Reconcile() noexcept {
    if (!ticks_ || !ticks_->HasStarted() || receiver_ == nullptr) {
        return;
    }

    auto* const steps = world_->GetSubsystem<NetStepSubsystem>();
    if (steps == nullptr) {
        return;
    }

    const NetControlReport report = ticks_->Control();
    WithPrediction(*steps, [&](NetClientPrediction::Scene& scene) noexcept {
        const uint64 begun = platform::MonotonicNanoseconds();
        if (prediction_->Reconcile(scene, report, *inputs_)) {
            prediction_->NoteCost(platform::MonotonicNanoseconds() - begun);
        }
    });
}

void NetClientHost::UpdateView() noexcept {
    const NetInterpolationSettings& settings = shared_.Replication().interpolation;
    const NetJoinAccepted& accepted = *session_->Accepted();
    const GameClock& clock = world_->Clock();
    // 배율이 0이면 멈춘 것과 같다.
    const bool runs = !clock.IsNetPaused() && clock.TimeScale() > 0.0;
    const double tickNs = runs ? 1.0e9 / (accepted.tickRate * clock.TimeScale()) : 0.0;
    view_.Update(static_cast<uint64>(tickNs), accepted.sendInterval, session_->Endpoint().NowNs(),
                 settings);
    const NetTrackSettings track{.stepSeconds = clock.Policy().fixedStepSeconds,
                                 .sendTicks = static_cast<double>(accepted.sendInterval),
                                 .extrapolateSeconds = settings.maxExtrapolateMs * 0.001,
                                 .halfLifeMs = shared_.Replication().prediction.smoothHalfLifeMs};
    const NetViewTime seen = settings.maxDelayMs != 0 ? view_.Time() : NetViewTime{};
    receiver_->SetView(seen, track);
    if (!calls_) {
        return;
    }

    // 시작하기 전의 tick은 이쪽의 것이 아니다. 보간하지 않으면 마지막에 받은 것을 본다.
    RpcTime time;
    if (ticks_ && ticks_->HasStarted()) {
        const NetTick newest = ticks_->NewestServerTick();
        time = {.tick = ticks_->TickAt(clock.FixedStepCount()).value,
                .fraction = static_cast<float>(world_->LastStep().interpolationAlpha),
                .viewTick = (seen.IsValid() ? seen.tick : newest).value,
                .viewFraction = static_cast<float>(seen.fraction)};
    }

    calls_->SetTime(time);
}

void NetClientHost::Interpolate() noexcept {
    if (receiver_ == nullptr || !session_) {
        return;
    }

    const uint64 nowNs = session_->Endpoint().NowNs();
    const uint64 elapsed = interpolatedNs_ != 0 ? nowNs - interpolatedNs_ : 0;
    interpolatedNs_ = nowNs;
    receiver_->Interpolate(static_cast<double>(elapsed) * 1.0e-9);
}

void NetClientHost::Send() noexcept {
    if (session_ && !sessionClosed_) {
        PrepareCalls();
        if (ticks_ && ticks_->HasStarted()) {
            const NetTickSettings settings = shared_.Replication().ticks;
            const NetConnection* connection = session_->Connection();
            ticks_->SetSettings(settings.ClockAt(0));
            ticks_->Advance(world_->Clock().FixedStepCount(),
                            world_->LastStep().interpolationAlpha);
            tick_ = ticks_->TickAt(world_->Clock().FixedStepCount());
            redundancy_ = settings.RedundancyAt(
                connection != nullptr ? connection->LossPercent(session_->Endpoint().NowNs())
                                      : 0.0);
        }

        if (auto sent = session_->Send(tick_); !sent) {
            HandleSocketFailure(sent.Error());
        }

        UpdateTicks();
    }
}

void NetClientHost::PrepareCalls() noexcept {
    if (!calls_ || closing_) {
        return;
    }

    if (const NetCloseReason failure = calls_->Failure(); failure != NetCloseReason::None) {
        // 까닭은 그것이 난 자리에서 남겼다.
        CloseSession(failure, failure == NetCloseReason::ReliableOverflow
                                  ? "Too many reliable RPCs wait for the server"
                                  : "This game has no memory for a reliable RPC");
        return;
    }

    NetConnection* connection = session_->Connection();
    calls_->BeginPass(shared_.Replication(), connection == nullptr || connection->IsUnstable());
    const bool hasNotes =
        shared_.WritesCaptureNotes() && receiver_ != nullptr && receiver_->CaptureNames();
    session_->Endpoint().SetCaptureNotes(hasNotes);
    if (connection != nullptr) {
        if (hasNotes) {
            connection->SetCaptureNames(receiver_->CaptureNames());
        }

        NetConnectionSender sender(*connection);
        calls_->SendMessages(sender);
    }
}

void NetClientHost::HandleSocketFailure(ErrorCode error) noexcept {
    if (!sessionClosed_) {
        Log::Error(LogNetGame, "The client socket failed: {Error}", ErrorCodeName(error));
        // 이미 나가는 중이었으면 그 까닭이 맞다. 알림이 서버에 닿지 못했을 뿐이다.
        end_.error = closing_ ? ErrorCode::None : error;
        end_.reason = closing_ ? closeReason_ : NetCloseReason::InternalError;
        end_.beforeJoin = !accepted_;
        (void)end_.text.TryAssign(closing_ ? closeText_.View()
                                           : StringView("The network connection failed"));
        sessionClosed_ = true;
        EndCalls(end_.reason);
    }
}

void NetClientHost::OnJoinAccepted(const NetJoinAccepted&) noexcept {
    // World는 Receive 밖에서 연다.
    accepted_ = true;
}

void NetClientHost::OnPlayerStart(const NetPlayerStart& start) noexcept {
    // World는 받은 GameState가 시작한다. 여기서는 플레이어를 시작해도 된다는 것만 적는다.
    start_.Allow(start, session_->Endpoint().NowNs(), session_->Endpoint().Watched());
    mayPlay_ = true;
    if (calls_) {
        calls_->SetStarted();
    }
}

bool NetClientHost::WriteFrames(NetConnection&, NetPacketWriter& packet, uint32) noexcept {
    // 입력이 먼저다. 서버가 그 tick을 돌리기 전에 닿아야 한다.
    if (ticks_ &&
        ticks_->WriteInput(packet, session_->Endpoint().NowNs(), redundancy_, inputs_.Get())) {
        return true;
    }

    return calls_ && calls_->WriteFrames(packet);
}

void NetClientHost::OnPacketFate(NetConnection&, const NetPacketFate& fate) noexcept {
    if (ticks_) {
        ticks_->OnPacketFate(fate);
    }

    if (calls_) {
        calls_->OnPacketFate(fate);
    }
}

void NetClientHost::OnMessageDelivered(NetConnection&, uint32 sequence) noexcept {
    if (calls_) {
        calls_->OnMessageDelivered(sequence);
    }
}

NetFrameOutcome NetClientHost::OnFrame(NetConnection& connection, NetFrameKind kind,
                                       NetBitReader& reader) noexcept {
    if (kind == NetFrameKind::Clock) {
        return ticks_ ? ticks_->ReadClock(reader, connection.LastReceiveNs(),
                                          session_->Endpoint().NowNs())
                      : NetFrameOutcome::Accepted;
    }

    if (kind != NetFrameKind::State) {
        return NetFrameOutcome::Rejected;
    }

    // World가 없으면 앞 World의 것이다. 새 World의 것은 WorldReady를 보낸 뒤에 온다.
    if (receiver_ == nullptr) {
        return NetFrameOutcome::Accepted;
    }

    const NetFrameOutcome outcome = Judge(receiver_->ReadState(reader, Stats()));
    if (outcome == NetFrameOutcome::Accepted && ticks_) {
        const NetTick tick = NetTick::FromWire(receiver_->Replication().LastServerTick());
        ticks_->OnServerTick(tick, connection.LastReceiveNs());
        view_.OnState(tick, connection.LastReceiveNs());
    }

    return outcome;
}

NetFrameOutcome NetClientHost::OnMessage(NetConnection&, Span<const uint8> message) noexcept {
    const uint8 kind = message.IsEmpty() ? uint8{0} : message[0];
    if (kind != NetLargeRecordMessageKind && kind != NetLevelBlockMessageKind &&
        kind != NetLevelClosedMessageKind && kind != NetLevelReloadMessageKind &&
        kind != NetRpcMessageKind) {
        return NetFrameOutcome::Rejected;
    }

    return receiver_ != nullptr ? Judge(receiver_->ReadMessage(message, Stats()))
                                : NetFrameOutcome::Accepted;
}

NetFrameOutcome NetClientHost::Judge(const Result<void>& read) noexcept {
    if (read) {
        return NetFrameOutcome::Accepted;
    }

    if (read.Error() == ErrorCode::OutOfMemory) {
        return NetFrameOutcome::Retry;
    }

    stateError_ = read.Error();
    return NetFrameOutcome::Rejected;
}

NetStatBlock* NetClientHost::Stats() noexcept {
    return session_ ? &session_->Endpoint().Stats().Host() : nullptr;
}

void NetClientHost::SettleReceiver() noexcept {
    if (receiver_ == nullptr) {
        return;
    }

    if ((!closing_ && !sessionClosed_) || settledNs_ == 0) {
        settledNs_ = platform::MonotonicNanoseconds();
    }

    if (session_ && session_->Accepted() != nullptr) {
        UpdateView();
    } else {
        receiver_->SetView({}, {});
    }

    receiver_->Settle(Stats(), settledNs_);
    if (closing_ || sessionClosed_) {
        return;
    }

    // 서버의 상태를 다시 맞출 길이 없으므로 위반 한도를 기다리지 않는다.
    if (stateError_ != ErrorCode::None) {
        Log::Error(LogNetGame, "The replicated state of the server cannot be read: {Error}",
                   ErrorCodeName(stateError_));
        CloseSession(NetCloseReason::ProtocolViolation,
                     "The replicated state of the server cannot be read");
    } else if (receiver_->Replication().HasRpcOverflow()) {
        // 까닭은 그것이 난 자리에서 남겼다.
        CloseSession(NetCloseReason::ReliableOverflow,
                     "Too many reliable RPCs of the server wait for an object to start");
    } else if (receiver_->Replication().HasTypeMismatch()) {
        WriteRosters();
        CloseSession(NetCloseReason::ContentMismatch,
                     "The content of this game differs from the server");
    } else if (!CloseWithoutEssential()) {
        RequestMismatched();
        ReportLevels();
    }
}

void NetClientHost::RunStarted() noexcept {
    if (receiver_ != nullptr) {
        receiver_->RunRpcs(Stats());
    }
}

void NetClientHost::ReleaseReceiver() noexcept {
    ReleaseTicks();
    if (receiver_ != nullptr) {
        receiver_->EndRpcs(Stats(), NetRpcDrop::WorldEnded);
    }

    calls_.Reset();
    receiver_ = nullptr;
    ForwardCheats(false);
}

void NetClientHost::ForwardCheats(bool enabled) noexcept {
    if (world_ == nullptr || world_->State() == WorldState::Destroyed) {
        return;
    }

    // 배포 빌드와 설정 문맥이 없는 엔진에는 치트가 없다.
    if (auto* cheats = world_->GetSubsystem<CheatSystem>()) {
        cheats->SetForwarder(enabled ? this : nullptr);
    }
}

Result<void> NetClientHost::SendServerLine(StringView line, StringBuilderBase& out) noexcept {
    if (line.TrimAscii().IsEmpty() ||
        !IsNetSessionText(line, PlayerController::MaxServerCommandBytes)) {
        return out.TryAppendFormat("a line for the server must have 1 to {} bytes and no control "
                                   "characters\n",
                                   PlayerController::MaxServerCommandBytes);
    }

    const auto* gameplay = world_ != nullptr && receiver_ != nullptr
                               ? world_->GetSubsystem<GameplayWorldSubsystem>()
                               : nullptr;
    if (gameplay == nullptr || State() != NetHostState::Started) {
        return out.TryAppend("this game is not playing on a server yet\n");
    }

    const auto sent = world_->With<PlayerController>(
        gameplay->ReceivedPlayerController(),
        [line](PlayerController& controller) noexcept { controller.SendServerCommand(line); });
    if (!sent) {
        return out.TryAppend("the server has not given this game a player controller yet\n");
    }

    const NetRpcDrop drop = calls_ ? calls_->LastDrop() : NetRpcDrop::Disconnected;
    return drop == NetRpcDrop::None
               ? out.TryAppend("sent to the server\n")
               : out.TryAppendFormat("not sent to the server ({})\n", NetRpcDropName(drop));
}

void NetClientHost::ReportUnconfirmed() const noexcept {
    StringBuilder<> names(NetAllocator());
    (void)calls_->Rpcs().DescribePending(names);
    if (!names.View().IsEmpty()) {
        Log::Info(LogNetGame,
                  "The session ended before the server confirmed these reliable RPCs, {Bytes} "
                  "bytes: {Rpcs}",
                  calls_->Rpcs().PendingBytes(), names.View());
    }
}

void NetClientHost::EndCalls(NetCloseReason reason) noexcept {
    ReleaseTicks();
    ForwardCheats(false);
    if (calls_) {
        if (IsAbnormalClose(reason)) {
            ReportUnconfirmed();
        }

        calls_->Close();
    }

    // 닫히기로 한 접속의 RPC로 게임 코드를 돌리지 않는다.
    if (receiver_ != nullptr) {
        receiver_->EndRpcs(Stats(), NetRpcDrop::Disconnected);
    }
}

void NetClientHost::ReportLevels() noexcept {
    // WorldReady보다 먼저 가면 서버가 거절한다.
    const NetSessionClientState state = session_->State();
    NetConnection* connection = session_->Connection();
    if (connection != nullptr &&
        (state == NetSessionClientState::Syncing || state == NetSessionClientState::Playing)) {
        NetConnectionSender sender(*connection);
        receiver_->SendLevelReports(sender, receiver_->IsReadyToStart());
    }
}

void NetClientHost::RequestMismatched() noexcept {
    NetConnection* connection = session_->Connection();
    // 꺼낸 객체는 전체 상태가 올 때까지 다시 알려지지 않으므로, 보낼 자리를 먼저 본다.
    while (connection != nullptr && connection->MessageRoom().now >= NetStateRequestBytes) {
        const NetObjectId object = receiver_->TakeMismatch();
        if (object.IsNull()) {
            return;
        }

        uint8 message[NetStateRequestBytes];
        const auto epoch = static_cast<uint8>(session_->Accepted()->worldNumber);
        WriteStateRequest({.worldEpoch = epoch, .object = object}, Span<uint8>(message));
        if (!connection->TrySendMessage(Span<const uint8>(message))) {
            receiver_->ReturnMismatch(object); // 메모리가 없다. 다음 수신 단계에 다시 한다
            return;
        }
    }
}

void NetClientHost::WriteRosters() noexcept {
    // 접속 앞에서 내용이 달라 거절된 것이면 World가 없다.
    if (world_ == nullptr || receiver_ == nullptr || wroteRosters_) {
        return;
    }

    wroteRosters_ = true;
    StringBuilder<> text(NetAllocator());
    String path(NetAllocator());
    auto written = DescribeNetRosters(*world_, text);
    written =
        written ? shared_.TryWriteStateFile("client-levels", text.View(), path) : Move(written);
    if (written) {
        Log::Error(LogNetGame,
                   "The content of this game differs from the server. {Skipped} saved objects were "
                   "skipped here because their type is unknown. Wrote the placed actors to "
                   "{Path}. If the log of the server names such a file too, compare the two",
                   CountSkippedObjects(*world_), path.View());
    } else {
        Log::Error(LogNetGame,
                   "The content of this game differs from the server. {Skipped} saved objects were "
                   "skipped here because their type is unknown. The placed actors could not be "
                   "written: {Error}",
                   CountSkippedObjects(*world_), ErrorCodeName(written.Error()));
    }
}

bool NetClientHost::ListSchemaTypes(Array<NetSchemaListType>& types) noexcept {
    // 배포한 게임은 제 타입을 밖에 알리지 않는다.
    return ROCKS_BUILD_RELEASE == 0 && net::ListSchemaTypes(schema_, types);
}

void NetClientHost::OnSchemaDiff(const NetSchemaDiff& diff) noexcept {
    // 필드를 읽으려고 표를 한 번 만든다. 접속하는 동안 쥐지 않으므로 여기에는 없다.
    NetReplicatedTypes replicated;
    TypeRegistry& types = shared_.engine->Types();
    const bool built = static_cast<bool>(replicated.TryBuild(types));
    StringBuilder<> text(NetAllocator());
    (void)DescribeSchemaDiff(diff, types, &schema_, built ? &replicated.Table() : nullptr, text);
    ForEachLine(text.View(), [](StringView line) noexcept {
        Log::Error(LogNetGame, "The replicated types of this game differ from the server: {Line}",
                   line);
    });
}

void NetClientHost::OnSessionClosed(const NetSessionEnd& end) noexcept {
    if (end.reason == NetCloseReason::ContentMismatch) {
        WriteRosters();
    }

    sessionClosed_ = true;
    EndCalls(end.reason);

    // 응답이 없던 주소면 다음 주소로 간다. 답이 있었으면 다른 주소도 같은 서버다.
    retries_ = end.beforeJoin && end.reason == NetCloseReason::Timeout && !handshakeDone_ &&
               end.handshakeReject == NetRejectReason::None && !closing_ &&
               address_ + 1 < addressCount_;
    end_.reason = end.reason;
    end_.handshakeReject = end.handshakeReject;
    end_.byServer = end.byServer;
    end_.beforeJoin = end.beforeJoin;
    // 글을 담지 못해도 까닭은 남는다.
    const bool local = !end.byServer && end.text.IsEmpty();
    (void)end_.text.TryAssign(local ? closeText_.View() : end.text);
    (void)end_.detail.TryAssign(end.detail);
}

void NetClientHost::OpenSessionWorld(GameInstance& game) noexcept {
    const char* failure = "The world of the server could not be opened";
    auto opened = TryOpenSessionWorld(game, failure);
    if (world_ == nullptr) {
        // 닫는 동안 게임이 여는 World가 서버를 기다리지 않게 한다.
        ReturnToStandalone(game);
    }

    // 여는 동안 게임이 나갔으면 실패가 아니다.
    if (!opened && !closing_) {
        Log::Error(LogNetGame, "Cannot enter world '{World}' of the server: {Error}",
                   session_->Accepted()->worldName, ErrorCodeName(opened.Error()));
        CloseSession(NetCloseReason::InternalError, failure);
    }
}

Result<void> NetClientHost::TryOpenSessionWorld(GameInstance& game, const char*& failure) noexcept {
    triedWorld_ = true;
    const NetJoinAccepted& accepted = *session_->Accepted();
    // 서버가 준 글을 파일 경로로 쓰지 않는다. 아는 이름만 연다.
    auto map = game.FindMap(accepted.worldName);
    if (!map) {
        failure = "This game does not have the world of the server";
        return Result<void>::Failure(map.Error());
    }

    if (map.Value().kind != WorldKind::Game && map.Value().kind != WorldKind::Tryout) {
        failure = "This game cannot play the world of the server";
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (game.HasPendingOpen()) {
        Log::Warning(LogNetGame, "The world of the server replaces the world the game asked for");
    }

    if (auto switched = game.SetNetMode(NetMode::Client); !switched) {
        return switched;
    }

    shared_.SetRole(config::NetworkRole::Client);
    map.Value().options = accepted.worldOptions;
    openingWorld_ = true;
    auto opened = game.OpenWorld(map.Value());
    openingWorld_ = false;
    if (!opened) {
        return opened;
    }

    if (world_ == nullptr) {
        // 여는 동안 hook이 World를 없앴다.
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (closing_) {
        return Result<void>::Success();
    }

    start_.Begin(session_->Endpoint().NowNs());
    return session_->TryReportWorldReady();
}

void NetClientHost::ReturnToStandalone(GameInstance& game) noexcept {
    auto switched = game.SetNetMode(NetMode::Standalone);
    (void)switched;
    shared_.SetRole(config::NetworkRole::Standalone);
}

Result<UniquePtr<NetWorldReceiver>> NetClientHost::AttachWorld(World& world) noexcept {
    using Attached = Result<UniquePtr<NetWorldReceiver>>;
    const NetJoinAccepted& accepted = *session_->Accepted();
    TimeStepPolicy policy = world.Clock().Policy();
    policy.fixedStepSeconds = 1.0 / accepted.tickRate;
    // 서버가 배율을 끝까지 올려도 따라간다(ServerLoop와 같은 하한이다).
    policy.maxSubsteps =
        math::Max(policy.maxSubsteps, static_cast<uint32>(DefaultMaxGlobalTimeDilation));
    if (auto set = world.Clock().SetPolicy(policy); !set) {
        return Attached::Failure(set.Error());
    }

    auto receiver = UniquePtr<NetWorldReceiver>::TryMake(NetAllocator(), world);
    if (!receiver) {
        return receiver;
    }

    const NetReplicationSettings settings = shared_.Replication();
    NetClientReplicationDesc desc;
    desc.maxNewNames = settings.maxNewNames;
    desc.warnClientWrites = settings.warnClientWrites;
    desc.verifyPlaced = settings.verifyDirty != 0;
    // 이쪽의 설정이 아니라 서버가 싣는 대로 읽는다.
    desc.recordGuards = (accepted.stateChecks & NetCheckRecordGuards) != 0;
    desc.checksum = (accepted.stateChecks & NetCheckStateSums) != 0;
    if (accepted.stateChecks != 0) {
        Log::Info(LogNetGame,
                  "The server sends replication checks, which make every record larger: guards "
                  "{Guards}, sums {Sums}",
                  desc.recordGuards, desc.checksum);
    }

    // 하위 4 bit만 온다.
    desc.worldEpoch = static_cast<uint8>(accepted.worldNumber);
    if (auto opened = receiver.Value()->TryOpen(desc); !opened) {
        return Attached::Failure(opened.Error());
    }

    if (auto same = CheckSchema(*receiver.Value(), world.Objects()); !same) {
        return Attached::Failure(same.Error());
    }

    auto calls = UniquePtr<NetClientCalls>::TryMake(
        NetAllocator(), world, *receiver.Value(), *session_, tick_,
        NetClientRpcsDesc{.settings = settings.rpc,
                          .worldEpoch = desc.worldEpoch,
                          .firstPacket = session_->Connection()->NextPacketNumber(),
                          .placed = &receiver.Value()->Placed()});
    if (!calls) {
        return Attached::Failure(calls.Error());
    }

    // 첫 단계 앞의 부름도 남긴다.
    receiver.Value()->Replication().RpcLog().BeginPass(settings.logRpc,
                                                       session_->Endpoint().NowNs());
    if (auto listening = calls.Value()->TryAttach(); !listening) {
        return Attached::Failure(listening.Error());
    }

    auto ticks = UniquePtr<NetClientTicks>::TryMake(
        NetAllocator(),
        NetClientTicksDesc{.clock = settings.ticks.ClockAt(1'000'000'000 / accepted.tickRate),
                           .worldEpoch = desc.worldEpoch,
                           .firstPacket = session_->Connection()->NextPacketNumber()});
    if (!ticks) {
        return Attached::Failure(ticks.Error());
    }

    auto inputs = UniquePtr<NetInputHistory>::TryMake(NetAllocator());
    auto prediction = UniquePtr<NetClientPrediction>::TryMake(NetAllocator());
    if (!inputs || !prediction) {
        return Attached::Failure(ErrorCode::OutOfMemory);
    }

    // 서버가 시작해도 된다고 할 때까지 스텝이 없다(9.16절).
    world.Clock().SetFixedAccumulationHeld(true);
    ticks_ = Move(ticks.Value());
    inputs_ = Move(inputs.Value());
    prediction_ = Move(prediction.Value());
    view_ = {};
    interpolatedNs_ = 0;
    countedTicks_ = {};
    countedPrediction_ = {};
    mayPlay_ = false;
    shared_.diagnostics.SetTickRate(accepted.tickRate);
    world_ = &world;
    receiver_ = receiver.Value().Get();
    calls_ = Move(calls.Value());
    ForwardCheats(true);
    DriveSteps(true);
    return receiver;
}

Result<void> NetClientHost::CheckSchema(const NetWorldReceiver& receiver,
                                        ObjectRegistry& objects) noexcept {
    NetSchemaDigest now;
    if (auto hashed = now.TryBuild(objects, receiver.Types().Table()); !hashed) {
        return hashed;
    }

    if (now.Hash() == schema_.Hash()) {
        return Result<void>::Success();
    }

    // 서버와 견준 것은 접속을 청할 때의 표다. 지금 표로 읽으면 번호가 어긋난다.
    StringBuilder<> changes(NetAllocator());
    (void)schema_.DescribeChanges(now, objects.Types(), changes);
    Log::Error(LogNetGame,
               "The replicated types changed after this game asked to join: {Changes}. Load the "
               "modules that replicate types before connecting",
               changes.View());
    CloseSession(NetCloseReason::SchemaMismatch,
                 "The replicated types of this game changed while it was joining");
    return Result<void>::Failure(ErrorCode::NotReady);
}

void NetClientHost::DetachWorld(GameInstance& game, World& world) noexcept {
    if (world_ != &world) {
        return;
    }

    world_ = nullptr;
    ReleaseReceiver();
    if (openingWorld_ || leftByGame_) {
        return;
    }

    // 게임이 다른 World로 떠났다. 새 World는 혼자 도는 게임이다.
    leftByGame_ = true;
    CloseSession(NetCloseReason::Quit, {});
    FlushClose();
    ReturnToStandalone(game);
}

bool NetClientHost::NeedsDefaultMap(const GameInstance& game) const noexcept {
    return !leftByGame_ && (world_ != nullptr || (triedWorld_ && game.CurrentWorld() == nullptr));
}

void NetClientHost::Disconnect() noexcept {
    if (phase_ == Phase::Done || closing_) {
        return;
    }

    if (session_ && !sessionClosed_) {
        CloseSession(NetCloseReason::Quit, {});
        return;
    }

    // 준비하는 중이거나 다음 주소로 넘어가려는 참이다.
    closing_ = true;
    if (!sessionClosed_ || retries_) {
        browser_.Reset();
        end_ = {};
        end_.reason = NetCloseReason::Quit;
        end_.beforeJoin = true;
        phase_ = Phase::Done;
    }
}

void NetClientHost::CloseSession(NetCloseReason reason, StringView text) noexcept {
    if (session_ && !sessionClosed_ && !closing_) {
        closing_ = true;
        closeReason_ = reason;
        (void)closeText_.TryAssign(text);
        EndCalls(reason);

        session_->Disconnect(reason, text);
    }
}

void NetClientHost::FlushClose() noexcept {
    for (uint32 index = 0; index < CloseSendCount; ++index) {
        Send();
    }
}

void NetClientHost::Fail(ErrorCode error, StringView text) noexcept {
    Log::Warning(LogNetGame, "Connecting failed: {Text} ({Error})", text, ErrorCodeName(error));
    end_ = {};
    end_.error = error;
    end_.beforeJoin = true;
    (void)end_.text.TryAssign(text);
    phase_ = Phase::Done;
}

NetHostState NetClientHost::State() const noexcept {
    if (closing_ || phase_ == Phase::Done) {
        return NetHostState::Closing;
    }

    if (phase_ != Phase::InSession) {
        return NetHostState::Preparing;
    }

    if (sessionClosed_) {
        return retries_ ? NetHostState::Connecting : NetHostState::Closing;
    }

    switch (session_->State()) {
    case NetSessionClientState::Idle:
    case NetSessionClientState::Connecting:
        return NetHostState::Connecting;
    case NetSessionClientState::Joining:
        return NetHostState::Joining;
    case NetSessionClientState::Loading:
        return NetHostState::Loading;
    case NetSessionClientState::Syncing:
        return NetHostState::Syncing;
    case NetSessionClientState::Playing:
        return start_.HasStarted() ? NetHostState::Started : NetHostState::Playing;
    case NetSessionClientState::Rejected:
    case NetSessionClientState::Closed:
        break;
    }

    return NetHostState::Closing;
}

NetHostEnd NetClientHost::TakeEnd() noexcept {
    return Move(end_);
}

UniquePtr<NetClientJob> NetClientHost::TakeJob() noexcept {
    return Move(job_);
}

} // namespace rocks::net
