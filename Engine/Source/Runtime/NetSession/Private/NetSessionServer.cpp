#include <NetSession/NetSessionServer.h>

#include <Core/Move.h>
#include <Crypto/Random.h>
#include <NetBase/NetTime.h>
#include <NetSession/NetSessionStats.h>

#include "NetLanGroup.h"
#include "NetSessionLog.h"
#include "NetSessionSecret.h"

namespace rocks::net {
namespace {

constexpr double SessionNanosecondsPerMillisecond = 1e6;
constexpr usize MismatchDetailBytes = 256;
// 거절한 상대의 타입 목록에서 다음 메시지를 기다리는 시간이다.
constexpr uint32 SchemaListTimeoutMs = 2'000;
// 두 값이 다르다는 것을 알아볼 만큼만 적는다.
constexpr usize MismatchHashBytes = 8;

double ElapsedMilliseconds(uint64 startNs, uint64 endNs) noexcept {
    return endNs > startNs ? static_cast<double>(endNs - startNs) / SessionNanosecondsPerMillisecond
                           : 0.0;
}

void AppendHashPrefix(StringBuilderBase& out, const NetSessionHash& hash) noexcept {
    if (hash == NetSessionHash{}) {
        (void)out.TryAppend("none");
        return;
    }

    for (usize index = 0; index < MismatchHashBytes; ++index) {
        (void)out.TryAppendFormat("{:02x}", hash.bytes[index]);
    }
}

void AppendAssetCount(StringBuilderBase& out, const NetContentSummary& content) noexcept {
    if (content.IsKnown()) {
        (void)out.TryAppendFormat(" of {} assets", content.assetCount);
    }
}

NetSessionPlayer* PlayerOf(NetConnection& connection) noexcept {
    return static_cast<NetSessionPlayer*>(connection.UserData());
}

bool ReceivesContent(const NetSessionPlayer& player) noexcept {
    return player.State() == NetPlayerState::Ready || player.State() == NetPlayerState::Playing;
}

// 닫히는 중이 아니고 상태가 state인지다. 연결이 있어야 한다.
bool IsOpenIn(const NetSessionPlayer& player, NetPlayerState state) noexcept {
    return player.State() == state && player.Connection().State() == NetConnectionState::Open;
}

} // namespace

const char* NetPlayerStateName(NetPlayerState state) noexcept {
    switch (state) {
    case NetPlayerState::Joining:
        return "joining";
    case NetPlayerState::Verifying:
        return "verifying";
    case NetPlayerState::Loading:
        return "loading";
    case NetPlayerState::Ready:
        return "ready";
    case NetPlayerState::Playing:
        return "playing";
    case NetPlayerState::WaitingSchemaList:
        return "waiting_schema_list";
    case NetPlayerState::Rejected:
        return "rejected";
    }

    return "unknown";
}

NetSessionServer::NetSessionServer() noexcept = default;

NetSessionServer::~NetSessionServer() noexcept {
    for (UniquePtr<NetSessionPlayer>& player : players_) {
        CancelVerification(*player);
    }
}

Result<void> NetSessionServer::TryInitialize(NetSessionServerDesc desc,
                                             NetSessionServerHandler& handler) noexcept {
    if (desc.endpoint.serverKey.IsEmpty() || desc.auth == nullptr || desc.limits.maxPlayers == 0 ||
        desc.limits.maxPending == 0 || desc.tickRate == 0 || desc.sendInterval == 0 ||
        (desc.stateChecks & ~NetStateCheckMask) != 0 || desc.queryLimits.perSecond == 0 ||
        !IsNetSessionText(desc.serverName, NetMaxServerNameBytes) ||
        !IsNetSessionText(desc.buildId, NetMaxBuildIdBytes)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto ready = TrySetWorld(desc.worldName, desc.worldOptions); !ready) {
        return ready;
    }

    if (auto registered = TryRegisterNetSessionStats(); !registered) {
        return registered;
    }

    if (auto assigned = serverName_.TryAssign(desc.serverName); !assigned) {
        return assigned;
    }

    if (auto assigned = buildId_.TryAssign(desc.buildId); !assigned) {
        return assigned;
    }

    if (auto ready = queryLimiter_.TryInitialize(desc.queryLimits.prefixPerSecond,
                                                 desc.queryLimits.prefixBurst);
        !ready) {
        return ready;
    }

    if (auto filled = crypto::TryFillRandom(
            Span<uint8>(reinterpret_cast<uint8*>(&instance_), sizeof(instance_)));
        !filled) {
        return filled;
    }

    // 정원을 넘은 접속도 까닭을 듣고 나가도록 자리를 남긴다.
    const uint32 needed = desc.limits.maxPlayers + 2 * desc.limits.maxPending;
    desc.endpoint.maxConnections =
        desc.endpoint.maxConnections > needed ? desc.endpoint.maxConnections : needed;
    handler_ = &handler;
    auth_ = desc.auth;
    limits_ = desc.limits;
    schemaHash_ = desc.schemaHash;
    contentHash_ = desc.contentHash;
    content_ = desc.content;
    tickRate_ = desc.tickRate;
    sendInterval_ = desc.sendInterval;
    stateChecks_ = desc.stateChecks;
    describeMismatch_ = desc.describeMismatch;
    skipContentCheck_ = desc.skipContentCheck;
    queryLimits_ = desc.queryLimits;
    if (desc.answersStatusQueries) {
        desc.endpoint.socket.multicastGroup = NetLanMulticastGroup(0);
    }

    if (auto ready = endpoint_.TryInitialize(Move(desc.endpoint), *this); !ready) {
        return ready;
    }

    endpoint_.SetRawHandler(desc.answersStatusQueries ? this : nullptr);
    return Result<void>::Success();
}

Result<void> NetSessionServer::TrySetWorld(StringView name, StringView options) noexcept {
    if (!IsNetSessionText(name, NetMaxWorldNameBytes) ||
        !IsNetSessionText(options, NetMaxWorldOptionsBytes)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const UniquePtr<NetSessionPlayer>& player : players_) {
        if (player->connection_ != nullptr && player->HasJoined()) {
            return Result<void>::Failure(ErrorCode::Busy);
        }
    }

    String newName(NetAllocator());
    if (auto assigned = newName.TryAssign(name); !assigned) {
        return assigned;
    }

    if (auto assigned = worldOptions_.TryAssign(options); !assigned) {
        return assigned;
    }

    worldName_.Swap(newName);
    ++worldNumber_;
    return Result<void>::Success();
}

Result<uint32> NetSessionServer::Receive(NetTick tick) noexcept {
    tick_ = tick;
    return endpoint_.Receive(tick);
}

Result<uint32> NetSessionServer::Send(NetTick tick) noexcept {
    tick_ = tick;
    UpdateTimeouts();
    auto sent = endpoint_.Send(tick);
    // 이번에 거절한 까닭이 나간 뒤에 닫는다.
    LimitPending();
    usize index = 0;
    while (index < players_.Size()) {
        if (players_[index]->connection_ == nullptr) {
            (void)players_.TryRemoveAt(index);
        } else {
            ++index;
        }
    }

    return sent;
}

NetSessionPlayer* NetSessionServer::FindPlayer(uint32 id) noexcept {
    for (UniquePtr<NetSessionPlayer>& player : players_) {
        if (player->id_ == id && player->connection_ != nullptr) {
            return player.Get();
        }
    }

    return nullptr;
}

uint32 NetSessionServer::SeatCount() const noexcept {
    uint32 count = 0;
    for (const UniquePtr<NetSessionPlayer>& player : players_) {
        const bool seated = player->HasJoined() || player->state_ == NetPlayerState::Verifying;
        count += player->connection_ != nullptr && seated ? 1 : 0;
    }

    return count;
}

void NetSessionServer::OnStateChanged(NetConnection& connection,
                                      NetConnectionState state) noexcept {
    if (state == NetConnectionState::Open) {
        AddPlayer(connection);
    } else if (state == NetConnectionState::Closed) {
        RemovePlayer(connection);
    }
}

void NetSessionServer::AddPlayer(NetConnection& connection) noexcept {
    auto player = UniquePtr<NetSessionPlayer>::TryMake(NetAllocator());
    if (!player || !players_.TryPushBack(Move(player.Value()))) {
        connection.Close(NetCloseReason::InternalError);
        return;
    }

    NetSessionPlayer& added = *players_[players_.Size() - 1];
    added.connection_ = &connection;
    added.id_ = connection.Id();
    added.openNs_ = connection.StartNs();
    added.openedAt_ = connection.StartedAt();
    added.timeoutMs_ = connection.Settings().timeoutMs;
    connection.SetUserData(&added);
    connection.SetReceiveLimits(NetMaxSessionMessageBytes, NetMaxPendingMessages);
}

void NetSessionServer::LimitPending() noexcept {
    // 거절한 연결을 먼저 닫는다. 거절 메시지는 이미 한 번 나갔고(Send의 뒤에서 부른다), ACK하지
    // 않는 상대를 기다리느라 자리를 내주지 않는다.
    constexpr NetPlayerState CloseOrder[] = {
        NetPlayerState::Rejected, NetPlayerState::WaitingSchemaList, NetPlayerState::Joining};
    uint32 pending = 0;
    for (const UniquePtr<NetSessionPlayer>& player : players_) {
        if (player->connection_ == nullptr) {
            continue;
        }

        for (const NetPlayerState state : CloseOrder) {
            pending += IsOpenIn(*player, state) ? 1 : 0;
        }
    }

    for (const NetPlayerState state : CloseOrder) {
        for (usize index = 0; index < players_.Size() && pending > limits_.maxPending; ++index) {
            NetSessionPlayer& player = *players_[index];
            if (player.connection_ == nullptr || !IsOpenIn(player, state)) {
                continue;
            }

            --pending;
            if (state == NetPlayerState::Joining) {
                endpoint_.Stats().Host().Add(StatSessionJoinPendingTimeout);
                player.connection_->Close(NetCloseReason::JoinTimeout);
            } else if (state == NetPlayerState::WaitingSchemaList) {
                player.connection_->Close(NetCloseReason::SchemaMismatch);
            } else {
                // 메시지를 잃은 상대도 닫기 frame에서 문구를 읽는다.
                player.connection_->Close(player.connection_->CloseReason(),
                                          player.connection_->CloseText());
            }
        }
    }
}

void NetSessionServer::CancelVerification(NetSessionPlayer& player) noexcept {
    if (player.authRequest_ != 0) {
        const uint64 request = player.authRequest_;
        player.authRequest_ = 0;
        auth_->CancelVerify(request);
    }
}

void NetSessionServer::RemovePlayer(NetConnection& connection) noexcept {
    endpoint_.Stats().Host().Add(connection.IsClosedByPeer()
                                     ? StatSessionClosedByPeer
                                     : NetSessionClosedStat(connection.CloseReason()));
    NetSessionPlayer* player = PlayerOf(connection);
    if (player == nullptr) {
        return;
    }

    CancelVerification(*player);
    if (player->HasJoined()) {
        Log::Info(LogNetSession, "Player {Conn} '{Name}' left: {Reason} after {Seconds} s",
                  player->id_, player->Name(), NetCloseReasonName(connection.CloseReason()),
                  ElapsedMilliseconds(player->openNs_, endpoint_.NowNs()) / 1000.0);
        handler_->OnPlayerLeft(*player);
    }

    // 지금 접속자를 도는 중일 수 있어 Send의 끝에서 뺀다.
    player->connection_ = nullptr;
    connection.SetUserData(nullptr);
}

NetFrameOutcome NetSessionServer::OnFrame(NetConnection& connection, NetFrameKind kind,
                                          NetBitReader& reader) noexcept {
    NetSessionPlayer* player = PlayerOf(connection);
    return player != nullptr && ReceivesContent(*player) ? handler_->OnFrame(*player, kind, reader)
                                                         : NetFrameOutcome::Rejected;
}

bool NetSessionServer::WriteFrames(NetConnection& connection, NetPacketWriter& packet,
                                   uint32 worker) noexcept {
    NetSessionPlayer* player = PlayerOf(connection);
    return player != nullptr && ReceivesContent(*player) &&
           handler_->WriteFrames(*player, packet, worker);
}

void NetSessionServer::OnFramesWritten() noexcept {
    handler_->OnFramesWritten();
}

bool NetSessionServer::WantsWholePacket(NetConnection& connection) noexcept {
    NetSessionPlayer* player = PlayerOf(connection);
    return player != nullptr && ReceivesContent(*player) && handler_->WantsWholePacket(*player);
}

void NetSessionServer::OnMessageDelivered(NetConnection& connection, uint32 sequence) noexcept {
    NetSessionPlayer* player = PlayerOf(connection);
    if (player != nullptr && ReceivesContent(*player)) {
        handler_->OnMessageDelivered(*player, sequence);
    }
}

void NetSessionServer::OnPacketFate(NetConnection& connection, const NetPacketFate& fate) noexcept {
    NetSessionPlayer* player = PlayerOf(connection);
    if (player != nullptr && ReceivesContent(*player)) {
        handler_->OnPacketFate(*player, fate);
    }
}

void NetSessionServer::OnStabilityChanged(NetConnection& connection, bool unstable) noexcept {
    NetSessionPlayer* player = PlayerOf(connection);
    if (player != nullptr && ReceivesContent(*player)) {
        handler_->OnStabilityChanged(*player, unstable);
    }
}

NetFrameOutcome NetSessionServer::OnMessage(NetConnection& connection,
                                            Span<const uint8> message) noexcept {
    NetSessionPlayer* player = PlayerOf(connection);
    if (player == nullptr) {
        return NetFrameOutcome::Rejected;
    }

    if (!HasExpectedSecrecy(connection, message)) {
        return NetFrameOutcome::Rejected;
    }

    if (message[0] >= NetFirstClientMessageKind) {
        return ReceivesContent(*player) ? handler_->OnMessage(*player, message)
                                        : NetFrameOutcome::Rejected;
    }

    bool handled = false;
    switch (static_cast<NetSessionMessageKind>(message[0])) {
    case NetSessionMessageKind::JoinRequest:
        handled = HandleJoinRequest(*player, message);
        break;
    case NetSessionMessageKind::WorldReady:
        handled = HandleWorldReady(*player, message);
        break;
    case NetSessionMessageKind::SchemaList:
        handled = HandleSchemaList(*player, message);
        break;
    default:
        break;
    }

    return handled ? NetFrameOutcome::Accepted : NetFrameOutcome::Rejected;
}

bool NetSessionServer::HandleJoinRequest(NetSessionPlayer& player,
                                         Span<const uint8> message) noexcept {
    if (player.state_ != NetPlayerState::Joining) {
        return false;
    }

    // 승인은 나중에 끝날 수 있다. 읽은 글이 가리키도록 메시지를 갖는다.
    if (!player.requestBytes_.TryAppend(message)) {
        player.connection_->Close(NetCloseReason::InternalError);
        return true;
    }

    if (!ReadJoinRequest(player.requestBytes_.View(), player.request_)) {
        player.requestBytes_.Clear();
        player.request_ = NetJoinRequest();
        return false;
    }

    if (RejectsBuild(player)) {
        return true;
    }

    if (SeatCount() >= limits_.maxPlayers) {
        RejectPlayer(player, NetCloseReason::ServerFull);
        return true;
    }

    player.state_ = NetPlayerState::Verifying;
    player.verifyNs_ = endpoint_.NowNs();
    player.verifyingAt_ = endpoint_.Watched();
    player.authRequest_ = nextAuthRequest_;
    ++nextAuthRequest_;
    NetAuthContext context;
    context.address = player.connection_->RemoteAddress();
    context.playerName = player.request_.playerName;
    context.handshakeHash = player.connection_->HandshakeHash();
    auth_->BeginVerify(player.authRequest_, player.request_.token, context, *this);
    return true;
}

void NetSessionServer::OnVerified(uint64 request, Result<NetAuthResult> result) noexcept {
    NetSessionPlayer* player = nullptr;
    for (UniquePtr<NetSessionPlayer>& candidate : players_) {
        player = request != 0 && candidate->authRequest_ == request ? candidate.Get() : player;
    }

    // 끊겼거나 시한이 지난 요청이다.
    if (player == nullptr) {
        return;
    }

    // 결과를 받았으니 이 뒤로 취소하지 않는다.
    player->authRequest_ = 0;
    if (player->connection_->State() != NetConnectionState::Open) {
        return;
    }

    endpoint_.Stats().Host().Record(StatSessionJoinAuthMs,
                                    ElapsedMilliseconds(player->verifyNs_, endpoint_.NowNs()));
    player->request_.token = {};
    if (!result) {
        // 확인하지 못한 것(서비스 장애)과 틀린 것은 운영자에게만 구분해 준다.
        Log::Info(LogNetSession, "Verifying player {Conn} failed with {Error}", player->id_,
                  ErrorCodeName(result.Error()));
        RejectPlayer(*player, NetCloseReason::AuthFailed);
        return;
    }

    NetAuthResult& identity = result.Value();
    if (!IsNetSessionText(identity.account.View(), NetMaxAccountIdBytes) ||
        !IsNetSessionText(identity.displayName.View(), NetMaxPlayerNameBytes)) {
        Log::Warning(LogNetSession, "The identity of player {Conn} has invalid text", player->id_);
        RejectPlayer(*player, NetCloseReason::AuthFailed);
        return;
    }

    player->identity_ = Move(identity);
    // 확인하는 동안 다음 World가 해시를 바꿨을 수 있다.
    if (!RejectsBuild(*player)) {
        ApprovePlayer(*player);
    }
}

bool NetSessionServer::RejectsBuild(NetSessionPlayer& player) noexcept {
    const NetJoinRequest& request = player.request_;
    if (!(request.schemaHash == schemaHash_)) {
        char storage[MismatchDetailBytes];
        FixedStringBuilder detail{Span<char>(storage)};
        (void)detail.TryAppend("server ");
        AppendHashPrefix(detail, schemaHash_);
        (void)detail.TryAppend(", client ");
        AppendHashPrefix(detail, request.schemaHash);
        RejectPlayer(player, NetCloseReason::SchemaMismatch, {}, detail.View(), describeMismatch_);
        return true;
    }

    // 둘 다 0이면 같은 것이 아니라 어느 쪽도 견줄 값이 없는 것이다.
    const bool sameContent =
        request.contentHash == contentHash_ && !(contentHash_ == NetSessionHash{});
    if (!sameContent && !skipContentCheck_) {
        char storage[MismatchDetailBytes];
        FixedStringBuilder detail{Span<char>(storage)};
        DescribeContent(request, detail);
        RejectPlayer(player, NetCloseReason::ContentMismatch, {}, detail.View());
        return true;
    }

    return false;
}

void NetSessionServer::ApprovePlayer(NetSessionPlayer& player) noexcept {
    char storage[NetMaxRejectTextBytes + 1];
    FixedStringBuilder reason{Span<char>(storage)};
    const bool approved = static_cast<bool>(handler_->ApproveJoin(player, reason));
    if (player.connection_ == nullptr || player.connection_->State() != NetConnectionState::Open) {
        return;
    }

    if (approved) {
        AcceptPlayer(player);
        return;
    }

    const bool valid = IsNetSessionText(reason.View(), NetMaxRejectTextBytes);
    RejectPlayer(player, NetCloseReason::Rejected, valid ? reason.View() : StringView());
}

void NetSessionServer::AcceptPlayer(NetSessionPlayer& player) noexcept {
    NetConnection& connection = *player.connection_;
    if (!crypto::TryFillRandom(Span<uint8>(player.resumeToken_))) {
        connection.Close(NetCloseReason::InternalError);
        return;
    }

    if (player.request_.rate != 0) {
        connection.SetMaxSendRate(player.request_.rate);
    }

    connection.SetReceiveLimits(NetMaxReliableMessageBytes, NetReliableWindow);
    if (player.timeoutMs_ != 0) {
        connection.SetTimeout(limits_.loadTimeoutMs > player.timeoutMs_ ? limits_.loadTimeoutMs
                                                                        : player.timeoutMs_);
    }

    NetJoinAccepted accepted;
    accepted.playerId = player.id_;
    accepted.tickRate = tickRate_;
    accepted.serverTick = tick_.ToWire();
    accepted.sendInterval = sendInterval_;
    accepted.stateChecks = stateChecks_;
    accepted.rate = connection.MaxSendRate();
    accepted.worldNumber = worldNumber_;
    accepted.worldName = worldName_.View();
    accepted.worldOptions = worldOptions_.View();
    accepted.resumeToken = Span<const uint8>(player.resumeToken_);
    uint8 buffer[NetMaxSessionMessageBytes];
    auto written = TryWriteJoinAccepted(accepted, Span<uint8>(buffer));
    if (!written ||
        !TrySendSessionMessage(connection, Span<const uint8>(buffer, written.Value()))) {
        connection.Close(NetCloseReason::InternalError);
        return;
    }

    player.state_ = NetPlayerState::Loading;
    connection.KeepCapturedMessages();
    const double elapsedMs = ElapsedMilliseconds(player.openNs_, endpoint_.NowNs());
    endpoint_.Stats().Host().Add(StatSessionJoinAccepted);
    endpoint_.Stats().Host().Record(StatSessionJoinTimeMs, elapsedMs);
    Log::Info(LogNetSession,
              "Player {Conn} '{Name}' joined in {Ms} ms: account '{Account}', {Platform}, build "
              "'{Build}', {Seats} of {Max} seats",
              player.id_, player.Name(), elapsedMs, player.Account(),
              NetPlatformName(player.request_.platform), player.request_.buildId, SeatCount(),
              limits_.maxPlayers);
    // 이 뒤에 생기는 이상한 증상의 원인일 수 있으므로 받은 자리에 남긴다.
    if (!(player.request_.contentHash == contentHash_)) {
        char storage[MismatchDetailBytes];
        FixedStringBuilder detail{Span<char>(storage)};
        DescribeContent(player.request_, detail);
        Log::Warning(LogNetSession,
                     "Player {Conn} '{Name}' has other content than this server and was let in "
                     "because the content check is off: {Detail}. Levels and prefabs may differ",
                     player.id_, player.Name(), detail.View());
    }
}

void NetSessionServer::DescribeContent(const NetJoinRequest& request,
                                       StringBuilderBase& out) const noexcept {
    (void)out.TryAppend("server ");
    AppendHashPrefix(out, contentHash_);
    AppendAssetCount(out, content_);
    (void)out.TryAppend(", client ");
    AppendHashPrefix(out, request.contentHash);
    AppendAssetCount(out, request.content);
    if (content_.IsKnown() && request.content.IsKnown()) {
        const bool sameAssets = content_.assetCount == request.content.assetCount &&
                                content_.assetsHash == request.content.assetsHash;
        (void)out.TryAppend(sameAssets ? "; the assets are the same but the data of some differs"
                                       : "; the two sides did not cook the same assets");
    }
}

void NetSessionServer::RejectPlayer(NetSessionPlayer& player, NetCloseReason reason,
                                    StringView text, StringView detail,
                                    bool asksForTypes) noexcept {
    player.state_ = NetPlayerState::Rejected;
    endpoint_.Stats().Host().Add(NetSessionRejectedStat(reason));
    Log::Info(LogNetSession,
              "Rejected player {Conn} '{Name}': {Reason}, text '{Text}', {Detail}, build '{Build}'",
              player.id_, player.request_.playerName, NetCloseReasonName(reason), text,
              detail.IsEmpty() ? StringView("no detail") : detail, player.request_.buildId);
    NetJoinRejected rejected;
    rejected.reason = reason;
    rejected.text = text;
    rejected.detail = describeMismatch_ ? detail : StringView();
    rejected.asksForTypes = asksForTypes;
    uint8 buffer[NetMaxSessionMessageBytes];
    auto written = TryWriteJoinRejected(rejected, Span<uint8>(buffer));
    // 보내지 못해도 Close가 사유를 싣는다.
    const bool sent = written && TrySendSessionMessage(*player.connection_,
                                                       Span<const uint8>(buffer, written.Value()));
    if (sent && asksForTypes) {
        player.state_ = NetPlayerState::WaitingSchemaList;
        player.listedAt_ = endpoint_.Watched();
        return;
    }

    player.connection_->CloseAfterMessages(reason, text);
}

bool NetSessionServer::HandleSchemaList(NetSessionPlayer& player,
                                        Span<const uint8> message) noexcept {
    if (player.state_ != NetPlayerState::WaitingSchemaList) {
        return false;
    }

    auto added = player.schemaList_.TryAdd(message);
    if (added) {
        // 느린 망에서도 다 받게 메시지마다 다시 센다. 메시지의 수가 정해져 있어 끝이 있다.
        player.listedAt_ = endpoint_.Watched();
        if (added.Value()) {
            AnswerSchemaList(player);
        }

        return true;
    }

    player.schemaList_.Clear();
    player.state_ = NetPlayerState::Rejected;
    if (added.Error() != ErrorCode::OutOfMemory) {
        return false; // 연결이 위반으로 닫는다
    }

    // 설명하지 못할 뿐 거절은 그대로다.
    player.connection_->CloseAfterMessages(NetCloseReason::SchemaMismatch);
    return true;
}

void NetSessionServer::AnswerSchemaList(NetSessionPlayer& player) noexcept {
    NetSchemaDiff diff;
    Array<uint8> message{NetAllocator()};
    auto answered = handler_->DescribeSchemaDiff(player, player.schemaList_, diff);
    if (answered) {
        answered = TryWriteSchemaDiff(diff, message);
    }

    player.schemaList_.Clear();
    player.state_ = NetPlayerState::Rejected;
    if (answered) {
        (void)TrySendSessionMessage(*player.connection_, message.View());
    } else if (answered.Error() != ErrorCode::Unsupported) {
        Log::Warning(LogNetSession, "Cannot tell player {Conn} which types differ: {Error}",
                     player.id_, ErrorCodeName(answered.Error()));
    }

    player.connection_->CloseAfterMessages(NetCloseReason::SchemaMismatch);
}

bool NetSessionServer::HandleWorldReady(NetSessionPlayer& player,
                                        Span<const uint8> message) noexcept {
    uint32 worldNumber = 0;
    if (player.state_ != NetPlayerState::Loading || !ReadWorldReady(message, worldNumber) ||
        worldNumber != worldNumber_) {
        return false;
    }

    player.state_ = NetPlayerState::Ready;
    player.connection_->SetTimeout(player.timeoutMs_);
    handler_->OnPlayerReady(player);
    return true;
}

Result<void> NetSessionServer::TryStartPlayer(NetSessionPlayer& player,
                                              bool hasPlayerState) noexcept {
    if (player.connection_ == nullptr || player.state_ != NetPlayerState::Ready) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    uint8 buffer[NetMaxSessionMessageBytes];
    auto written = TryWritePlayerStart(
        {.worldNumber = worldNumber_, .hasPlayerState = hasPlayerState}, Span<uint8>(buffer));
    if (!written) {
        return Result<void>::Failure(written.Error());
    }

    auto sent =
        TrySendSessionMessage(*player.connection_, Span<const uint8>(buffer, written.Value()));
    if (!sent) {
        return Result<void>::Failure(sent.Error());
    }

    player.state_ = NetPlayerState::Playing;
    return Result<void>::Success();
}

void NetSessionServer::UpdateTimeouts() noexcept {
    const NetWatchedTime now = endpoint_.Watched();
    NetStatBlock& stats = endpoint_.Stats().Host();
    uint32 pending = 0;
    for (usize index = 0; index < players_.Size(); ++index) {
        NetSessionPlayer& player = *players_[index];
        if (player.connection_ == nullptr ||
            player.connection_->State() != NetConnectionState::Open) {
            continue;
        }

        if (player.state_ == NetPlayerState::Joining) {
            if (now.NsSince(player.openedAt_) >= NetMsToNs(limits_.joinTimeoutMs)) {
                stats.Add(StatSessionJoinPendingTimeout);
                player.connection_->Close(NetCloseReason::JoinTimeout);
            } else {
                ++pending;
            }
        } else if (player.state_ == NetPlayerState::Verifying &&
                   now.NsSince(player.verifyingAt_) >= NetMsToNs(limits_.authTimeoutMs)) {
            CancelVerification(player);
            RejectPlayer(player, NetCloseReason::AuthTimeout);
        } else if (player.state_ == NetPlayerState::WaitingSchemaList &&
                   now.NsSince(player.listedAt_) >= NetMsToNs(SchemaListTimeoutMs)) {
            player.connection_->Close(NetCloseReason::SchemaMismatch);
        }
    }

    stats.Set(StatSessionJoinPending, pending);
    stats.Set(StatSessionPlayers, SeatCount());
}

} // namespace rocks::net
