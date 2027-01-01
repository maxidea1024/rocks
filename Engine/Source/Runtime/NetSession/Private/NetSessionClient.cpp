#include <NetSession/NetSessionClient.h>

#include <Core/Move.h>
#include <NetSession/NetSessionStats.h>

#include "NetSessionLog.h"
#include "NetSessionSecret.h"

namespace rocks::net {

const char* NetSessionClientStateName(NetSessionClientState state) noexcept {
    switch (state) {
    case NetSessionClientState::Idle:
        return "idle";
    case NetSessionClientState::Connecting:
        return "connecting";
    case NetSessionClientState::Joining:
        return "joining";
    case NetSessionClientState::Loading:
        return "loading";
    case NetSessionClientState::Syncing:
        return "syncing";
    case NetSessionClientState::Playing:
        return "playing";
    case NetSessionClientState::Rejected:
        return "rejected";
    case NetSessionClientState::Closed:
        return "closed";
    }

    return "unknown";
}

NetSessionClient::NetSessionClient() noexcept = default;

NetSessionClient::~NetSessionClient() noexcept = default;

Result<void> NetSessionClient::TryConnect(NetSessionClientDesc desc,
                                          NetSessionClientHandler& handler) noexcept {
    if (state_ != NetSessionClientState::Idle) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!desc.endpoint.serverKey.IsEmpty() ||
        (desc.secret && (desc.secret->IsEmpty() || !desc.request.token.IsEmpty()))) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 연결이 열릴 때까지 호출자의 글을 붙잡지 않도록 지금 메시지로 만든다.
    uint8 buffer[NetMaxSessionMessageBytes];
    auto written = TryWriteJoinRequest(desc.request, Span<uint8>(buffer));
    if (!written) {
        return Result<void>::Failure(written.Error());
    }

    if (auto stored = requestBytes_.TryAppend(Span<const uint8>(buffer, written.Value()));
        !stored) {
        return stored;
    }

    if (auto registered = TryRegisterNetSessionStats(); !registered) {
        return registered;
    }

    if (auto ready = endpoint_.TryInitialize(Move(desc.endpoint), *this); !ready) {
        return ready;
    }

    auto connection = endpoint_.TryConnect(desc.address, desc.serverPublicKey);
    if (!connection) {
        return Result<void>::Failure(connection.Error());
    }

    handler_ = &handler;
    connection_ = connection.Value();
    secret_ = Move(desc.secret);
    state_ = NetSessionClientState::Connecting;
    return Result<void>::Success();
}

void NetSessionClient::OnStateChanged(NetConnection& connection,
                                      NetConnectionState state) noexcept {
    if (state == NetConnectionState::Open) {
        SendJoinRequest(connection);
    } else if (state == NetConnectionState::Closed) {
        HandleClosed(connection);
    }
}

void NetSessionClient::SendJoinRequest(NetConnection& connection) noexcept {
    state_ = NetSessionClientState::Joining;
    if (secret_) {
        // 증명은 이 연결에만 맞는다. 요청에 넣어 다시 쓴다.
        uint8 proof[NetSharedSecretProofBytes];
        uint8 buffer[NetMaxSessionMessageBytes];
        NetJoinRequest request;
        bool ready = ReadJoinRequest(requestBytes_.View(), request) &&
                     secret_->TryProve(connection.HandshakeHash(), Span<uint8>(proof));
        request.token = Span<const uint8>(proof);
        auto written = TryWriteJoinRequest(request, Span<uint8>(buffer));
        ready = ready && written;
        if (ready) {
            requestBytes_.Clear();
            ready = static_cast<bool>(
                requestBytes_.TryAppend(Span<const uint8>(buffer, written.Value())));
        }

        if (!ready) {
            connection.Close(NetCloseReason::InternalError);
            return;
        }
    }

    if (!TrySendSessionMessage(connection, requestBytes_.View())) {
        connection.Close(NetCloseReason::InternalError);
    }
}

void NetSessionClient::HandleClosed(NetConnection& connection) noexcept {
    endpoint_.Stats().Host().Add(NetSessionClosedStat(connection.CloseReason()));
    NetSessionEnd end;
    end.reason = connection.CloseReason();
    end.text = connection.CloseText();
    end.handshakeReject = connection.RejectReason();
    end.byServer = connection.IsClosedByPeer();
    end.beforeJoin = acceptedBytes_.IsEmpty();
    NetJoinRejected rejected;
    if (!rejectedBytes_.IsEmpty() && ReadJoinRejected(rejectedBytes_.View(), rejected)) {
        end.reason = rejected.reason;
        end.text = rejected.text;
        end.detail = rejected.detail;
        end.byServer = true;
    }

    const NetSessionClientState last = state_;
    state_ = NetSessionClientState::Closed;
    connection_ = nullptr;
    Log::Info(LogNetSession, "Session ended while {State}: {Reason}, text '{Text}', {Detail}",
              NetSessionClientStateName(last), NetCloseReasonName(end.reason), end.text,
              end.detail.IsEmpty() ? StringView("no detail") : end.detail);
    // TryConnect 안에서 닫혔으면 아직 없다.
    if (handler_ != nullptr) {
        handler_->OnSessionClosed(end);
    }
}

NetFrameOutcome NetSessionClient::OnFrame(NetConnection& connection, NetFrameKind kind,
                                          NetBitReader& reader) noexcept {
    return ReceivesContent() ? handler_->OnFrame(connection, kind, reader)
                             : NetFrameOutcome::Rejected;
}

bool NetSessionClient::WriteFrames(NetConnection& connection, NetPacketWriter& packet,
                                   uint32 worker) noexcept {
    return readyDelivered_ && handler_->WriteFrames(connection, packet, worker);
}

void NetSessionClient::OnMessageDelivered(NetConnection& connection, uint32 sequence) noexcept {
    if (ReceivesContent()) {
        readyDelivered_ = readyDelivered_ || sequence == readySequence_;
        handler_->OnMessageDelivered(connection, sequence);
    }
}

void NetSessionClient::OnPacketFate(NetConnection& connection, const NetPacketFate& fate) noexcept {
    if (ReceivesContent()) {
        handler_->OnPacketFate(connection, fate);
    }
}

void NetSessionClient::OnStabilityChanged(NetConnection& connection, bool unstable) noexcept {
    if (Accepted() != nullptr) {
        handler_->OnStabilityChanged(connection, unstable);
    }
}

NetFrameOutcome NetSessionClient::OnMessage(NetConnection& connection,
                                            Span<const uint8> message) noexcept {
    if (!HasExpectedSecrecy(connection, message)) {
        return NetFrameOutcome::Rejected;
    }

    if (message[0] >= NetFirstClientMessageKind) {
        return ReceivesContent() ? handler_->OnMessage(connection, message)
                                 : NetFrameOutcome::Rejected;
    }

    return HandleSessionMessage(connection, message) ? NetFrameOutcome::Accepted
                                                     : NetFrameOutcome::Rejected;
}

bool NetSessionClient::HandleSessionMessage(NetConnection& connection,
                                            Span<const uint8> message) noexcept {
    switch (static_cast<NetSessionMessageKind>(message[0])) {
    case NetSessionMessageKind::JoinRejected:
        return HandleRejected(connection, message);
    case NetSessionMessageKind::JoinAccepted:
        return HandleAccepted(connection, message);
    case NetSessionMessageKind::PlayerStart:
        return HandlePlayerStart(message);
    case NetSessionMessageKind::SchemaDiff:
        return HandleSchemaDiff(connection, message);
    default:
        return false;
    }
}

bool NetSessionClient::HandleRejected(NetConnection& connection,
                                      Span<const uint8> message) noexcept {
    NetJoinRejected rejected;
    if (state_ != NetSessionClientState::Joining || !ReadJoinRejected(message, rejected)) {
        return false;
    }

    (void)rejectedBytes_.TryAppend(message);
    if (rejected.asksForTypes && SendSchemaList(connection)) {
        state_ = NetSessionClientState::Rejected;
        return true;
    }

    // 자세한 까닭을 받았으니 서버가 닫기를 기다리지 않는다. 서버도 자리를 바로 비운다.
    connection.Close(rejected.reason);
    return true;
}

bool NetSessionClient::SendSchemaList(NetConnection& connection) noexcept {
    Array<NetSchemaListType> types{NetAllocator()};
    if (!handler_->ListSchemaTypes(types)) {
        return false;
    }

    uint8 buffer[NetMaxSessionMessageBytes];
    const uint32 parts = NetSchemaListPartCount(types.Size());
    for (uint32 part = 0; part < parts; ++part) {
        auto written = TryWriteSchemaListPart(types.View(), part, Span<uint8>(buffer));
        if (!written ||
            !TrySendSessionMessage(connection, Span<const uint8>(buffer, written.Value()))) {
            return false;
        }
    }

    return true;
}

bool NetSessionClient::HandleSchemaDiff(NetConnection& connection,
                                        Span<const uint8> message) noexcept {
    if (state_ != NetSessionClientState::Rejected) {
        return false;
    }

    NetSchemaDiff diff;
    auto read = TryReadSchemaDiff(message, diff);
    if (read) {
        handler_->OnSchemaDiff(diff);
    } else {
        Log::Warning(LogNetSession,
                     "The answer of the server about the types that differ cannot be read: {Error}",
                     ErrorCodeName(read.Error()));
    }

    // 답은 하나다. 거절된 까닭은 rejectedBytes_에 있다.
    connection.Close(NetCloseReason::SchemaMismatch);
    return read || read.Error() == ErrorCode::OutOfMemory;
}

bool NetSessionClient::HandleAccepted(NetConnection& connection,
                                      Span<const uint8> message) noexcept {
    NetJoinAccepted accepted;
    if (state_ != NetSessionClientState::Joining || !ReadJoinAccepted(message, accepted)) {
        return false;
    }

    if (!acceptedBytes_.TryAppend(message)) {
        connection.Close(NetCloseReason::InternalError);
        return true;
    }

    // 갖고 있는 사본을 가리키게 다시 읽는다. 방금 읽혔으므로 실패하지 않는다.
    (void)ReadJoinAccepted(acceptedBytes_.View(), accepted_);
    state_ = NetSessionClientState::Loading;
    connection.KeepCapturedMessages();
    Log::Info(LogNetSession, "Joined as player {Player}: world '{World}', tick rate {TickRate}",
              accepted_.playerId, accepted_.worldName, accepted_.tickRate);
    handler_->OnJoinAccepted(accepted_);
    return true;
}

bool NetSessionClient::HandlePlayerStart(Span<const uint8> message) noexcept {
    NetPlayerStart start;
    if (state_ != NetSessionClientState::Syncing || !ReadPlayerStart(message, start) ||
        start.worldNumber != accepted_.worldNumber) {
        return false;
    }

    state_ = NetSessionClientState::Playing;
    handler_->OnPlayerStart(start);
    return true;
}

Result<void> NetSessionClient::TryReportWorldReady() noexcept {
    if (state_ != NetSessionClientState::Loading || connection_ == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    uint8 buffer[NetMaxSessionMessageBytes];
    auto written = TryWriteWorldReady(accepted_.worldNumber, Span<uint8>(buffer));
    if (!written) {
        return Result<void>::Failure(written.Error());
    }

    auto sent = TrySendSessionMessage(*connection_, Span<const uint8>(buffer, written.Value()));
    if (!sent) {
        return Result<void>::Failure(sent.Error());
    }

    readySequence_ = sent.Value();
    state_ = NetSessionClientState::Syncing;
    return Result<void>::Success();
}

void NetSessionClient::Disconnect(NetCloseReason reason, StringView text) noexcept {
    if (connection_ != nullptr) {
        connection_->Close(reason, text);
    }
}

} // namespace rocks::net
