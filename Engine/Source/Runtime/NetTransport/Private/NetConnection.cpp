#include <NetTransport/NetConnection.h>

#include <Base/Compiler.h>
#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Crypto/Random.h>
#include <NetBase/NetJobRunner.h>
#include <NetBase/NetMemory.h>
#include <NetBase/NetTime.h>
#include <NetTransport/NetFrameReader.h>
#include <NetTransport/NetPacketWriter.h>
#include <NetTransport/NetTransportStats.h>
#include <Platform/Clock.h>

#include "NetHandshakeClient.h"
#include "NetLaneKeepAlive.h"
#include "NetReceivedPacket.h"
#include "NetTransportLog.h"
#include "NetWire.h"

namespace rocks::net {
namespace {

constexpr uint64 ConnectionNanosecondsPerSecond = 1'000'000'000;
constexpr double ConnectionNanosecondsPerMillisecond = 1e6;
constexpr uint64 AckDelayNanosecondsPerMicrosecond = 1000;
// 상대가 첫 패킷을 받았는지 모르는 동안 Open을 다시 보내는 간격이다.
constexpr uint64 OpenRepeatNs = 100'000'000;
constexpr uint32 CloseSendCount = 3;
// CloseAfterMessages가 도착을 기다리는 시간이다.
constexpr uint64 CloseFlushNs = 2'000'000'000;
// 침묵에 한 번에 더하는 가장 긴 시간이다. 이보다 오래 갱신하지 못했으면 이쪽이 멈춰 있던 것이다.
constexpr uint64 MaxWatchedStepNs = 1'000'000'000;
constexpr uint32 LossBurstLength = 3;
// 이만큼 이어서 받지 못하면 알린다.
constexpr uint32 RetriesBeforeWarning = 16;
// 표본이 평활값의 이 배를 넘고 차이가 최소 폭보다 크면 급증이다.
constexpr uint64 RttSpikeFactor = 2;
constexpr uint64 RttSpikeMinimumNs = 20'000'000;
// 봉인·열기 시간은 이만큼에 한 번 잰다(시계를 읽는 값이 재는 값과 비슷하다).
constexpr uint32 CryptoSampleInterval = 64;
// 난수 하나만 든 확인 패킷의 크기다: 머리, 종류 1, 난수 8, tag.
constexpr usize PathPacketBytes = NetTransportHeaderBytes + 1 + 8 + crypto::DatagramTagBytes;
// 수신 lane이 보내는 keep-alive다. 경로 확인과 모양이 같고 난수가 0이다.
constexpr usize LanePingBodyBytes = 1 + 8;
constexpr usize LanePingBytes = PathPacketBytes;
static_assert(LanePingBytes <= NetLanePingRoom);
// 한 번의 송신이 만드는 경로 확인의 수다: 답 하나와 확인 하나.
constexpr uint32 PathPacketsPerSend = 2;

// 0이 아닌 난수다. 실패하면 0이다.
uint64 MakeNonce() noexcept {
    uint8 bytes[sizeof(uint64)];
    uint64 value = 0;
    while (value == 0) {
        if (!crypto::TryFillRandom(Span<uint8>(bytes))) {
            return 0;
        }

        value = LoadLittleEndian<uint64>(bytes);
    }

    return value;
}

// 항목 가운데 위 계층의 것이다. 연결의 메시지 조각은 앞과 뒤에만 있다.
Span<const NetPacketItem> ClientItems(Span<const NetPacketItem> items) noexcept {
    usize begin = 0;
    usize end = items.Size();
    while (begin != end && items[begin].kind == NetPacketItemMessage) {
        ++begin;
    }

    while (end != begin && items[end - 1].kind == NetPacketItemMessage) {
        --end;
    }

    return Span<const NetPacketItem>(items.Data() + begin, end - begin);
}

double ToMilliseconds(uint64 nanoseconds) noexcept {
    return static_cast<double>(nanoseconds) / ConnectionNanosecondsPerMillisecond;
}

uint32 ToWholeMilliseconds(uint64 nanoseconds) noexcept {
    return static_cast<uint32>(ToMilliseconds(nanoseconds));
}

// text를 limit byte 안에서 UTF-8 경계로 자른 길이다.
usize TruncatedByteCount(StringView text, usize limit) noexcept {
    usize count = text.ByteCount();
    if (count > limit) {
        count = limit;
        while (count != 0 && (static_cast<uint8>(text.Data()[count]) & 0xC0) == 0x80) {
            --count;
        }
    }

    return count;
}

} // namespace

NetConnection::NetConnection(ConstructionKey, uint32 id, const NetConnectionSettings& settings,
                             NetConnectionClient& client) noexcept
    : settings_(settings), client_(&client), id_(id), queue_(NetAllocator()),
      sealed_(NetAllocator()), sealedBytes_(NetAllocator()) {
}

NetConnection::~NetConnection() noexcept = default;

Result<void> NetConnection::TryInitialize() noexcept {
    // 한 tick에 보내는 것이, 4분의 1을 쓴 채로도 들어가야 한다(UpdateTime이 그 위에서 늘린다).
    // 끝에서 끊지 않으려고 건너뛰는 자리도 센다.
    NetSendLedgerDesc ledger = settings_.ledger;
    const usize perTick = (usize{settings_.maxPacketsPerSend} + 1) * NetMaxPacketItems;
    ledger.firstItems = math::Max(ledger.firstItems, static_cast<uint32>(perTick * 2));
    if (auto ready = ledger_.TryInitialize(ledger); !ready) {
        return ready;
    }

    if (auto ready = events_.TryInitialize(settings_.eventCapacity); !ready) {
        return ready;
    }

    if (auto ready = reliable_.TryInitialize(settings_.reliable); !ready) {
        return ready;
    }

    const usize perSend = usize{settings_.maxPacketsPerSend} + PathPacketsPerSend;
    if (auto ready = sealed_.TryResize(perSend); !ready) {
        return ready;
    }

    if (auto ready = sealedBytes_.TryResize(perSend * NetMaxDatagramBytes); !ready) {
        return ready;
    }

    capture_.SetCapacity(settings_.captureBytes);
    return stats_.TryInitialize(NetStatScope::Connection);
}

void NetConnection::AttachSession(crypto::ChannelSession session, uint32 remoteIndex,
                                  uint64 receiveNs, uint64 nowNs,
                                  NetWatchedTime startedAt) noexcept {
    nowNs_ = nowNs;
    startedAt_ = startedAt;
    session_ = Move(session);
    nextNumber_.Store<platform::MemoryOrder::Release>(session_.send.NextCounter());
    remoteIndex_ = remoteIndex;
    startNs_ = nowNs;
    lastReceiveNs_ = receiveNs;
    heard_ = true; // 여는 응답을 받은 것이다
    violationStartNs_ = nowNs;
    receiveWindowNs_ = receiveNs;
    startsWithoutSample_ = 0; // 접속하는 동안의 멈춤은 표본과 상관없다
    // 열리기 전에 정한 상한은 지킨다.
    if (maximumRate_ == 0) {
        maximumRate_ = accepted_ ? settings_.rate.maximum : settings_.clientMaximumRate;
    }

    ResetRate(nowNs);
}

void NetConnection::AddEvent(NetConnectionEventKind kind, uint32 first, uint32 second) noexcept {
    NetConnectionEvent event;
    event.timeNs = nowNs_;
    event.tick = tick_.ToWire();
    event.first = first;
    event.second = second;
    event.kind = kind;
    events_.Add(event);
}

void NetConnection::SetState(NetConnectionState state) noexcept {
    state_ = state;
    AddEvent(NetConnectionEventKind::StateChanged, static_cast<uint32>(state),
             static_cast<uint32>(closeReason_));
    client_->OnStateChanged(*this, state);
}

void NetConnection::Close(NetCloseReason reason, StringView text) noexcept {
    NetJobRunner::RequireOutsideJob("NetConnection::Close was called while packets are written");
    // 남은 항목을 놓는 동안 위 계층이 부른 것이거나 이 송신에서 끝날 것이면 이미 닫히고 있다.
    if (state_ == NetConnectionState::Closing || state_ == NetConnectionState::Closed ||
        dropping_ || isFinishing_) {
        return;
    }

    closeReason_ = reason;
    StoreCloseText(text);
    // 상대가 듣지 않는 것을 안다면 인사할 까닭이 없다.
    if (state_ == NetConnectionState::Connecting || reason == NetCloseReason::Timeout) {
        FinishClose();
        return;
    }

    SetState(NetConnectionState::Closing);
}

Result<uint32> NetConnection::TrySendMessage(Span<const uint8> message,
                                             const NetMessageOptions& options) noexcept {
    NetJobRunner::RequireOutsideJob(
        "NetConnection::TrySendMessage was called while packets are written");
    if (state_ != NetConnectionState::Open || dropping_ || closeAfterMessages_) {
        return Result<uint32>::Failure(ErrorCode::NotReady);
    }

    auto queued = reliable_.TryQueue(message, options);
    if (!queued && queued.Error() == ErrorCode::CapacityExceeded) {
        // 하나라도 빠지면 순서 보장이 깨지므로 이어 갈 수 없다.
        Close(NetCloseReason::ReliableOverflow);
    }

    return queued;
}

NetMessageRoom NetConnection::MessageRoom() const noexcept {
    const bool canSend = state_ == NetConnectionState::Open && !dropping_ && !closeAfterMessages_;
    return canSend ? reliable_.Room() : NetMessageRoom{};
}

void NetConnection::SetMaxSendRate(uint32 bytesPerSecond) noexcept {
    NetJobRunner::RequireOutsideJob(
        "NetConnection::SetMaxSendRate was called while packets are written");
    const uint32 limit = accepted_ ? settings_.rate.maximum : settings_.clientMaximumRate;
    const uint32 floor = settings_.rate.minimum < limit ? settings_.rate.minimum : limit;
    maximumRate_ = bytesPerSecond < limit ? bytesPerSecond : limit;
    maximumRate_ = maximumRate_ > floor ? maximumRate_ : floor;
    ResetRate(nowNs_);
}

void NetConnection::CloseAfterMessages(NetCloseReason reason, StringView text) noexcept {
    NetJobRunner::RequireOutsideJob(
        "NetConnection::CloseAfterMessages was called while packets are written");
    if (state_ != NetConnectionState::Open || reliable_.QueuedBytes() == 0) {
        Close(reason, text);
        return;
    }

    // 이 송신에서 끝나기로 했으면 그 까닭이 남는다.
    if (closeAfterMessages_ || dropping_ || isFinishing_) {
        return;
    }

    closeAfterMessages_ = true;
    hasCloseStart_ = false; // 다음 갱신이 정한다
    closeReason_ = reason;
    StoreCloseText(text);
}

void NetConnection::ResetRate(uint64 nowNs) noexcept {
    NetRateLimits limits = settings_.rate;
    limits.maximum = maximumRate_;
    rate_.Reset(limits, nowNs);
    provenRate_ = rate_.BytesPerSecond();
    stats_.Set(StatRateCurrent, static_cast<double>(rate_.BytesPerSecond()));
}

void NetConnection::UpdateRate(uint64 nowNs) noexcept {
    if (rate_.IsDue(nowNs)) {
        const uint32 before = rate_.BytesPerSecond();
        NoteRateChange(rate_.Evaluate(MakeRateSample(nowNs), nowNs), before);
    }

    budget_.Refill(nowNs, rate_.BytesPerSecond(), settings_.messageSharePercent);
}

NetRateSample NetConnection::MakeRateSample(uint64 nowNs) const noexcept {
    NetRateSample sample;
    sample.lossPercent = loss_.Percent(nowNs, NetLossWindow::ShortBuckets);
    sample.lossSampleCount = loss_.SampleCount(nowNs, NetLossWindow::ShortBuckets);
    if (rtt_.HasSample()) {
        sample.smoothedRttNs = rtt_.SmoothedNs();
        sample.minimumRttNs = rtt_.MinimumNs();
    }

    return sample;
}

void NetConnection::NoteRateChange(NetRateChange change, uint32 before) noexcept {
    if (change != NetRateChange::None) {
        stats_.Add(change == NetRateChange::Lowered ? StatRateAdjustDown : StatRateAdjustUp);
        stats_.Set(StatRateCurrent, static_cast<double>(rate_.BytesPerSecond()));
        AddEvent(NetConnectionEventKind::RateChanged, before, rate_.BytesPerSecond());
    }
}

void NetConnection::NoteProgress() noexcept {
    loss_.Mark(nowNs_);
    provenRate_ = rate_.BytesPerSecond();
    wasCongested_ = NetRateController::IsCongested(MakeRateSample(nowNs_));
}

void NetConnection::RestoreRate() noexcept {
    // 소식이 없던 동안 시간으로 정한 손실은 상대가 멈춰서 생긴 것이다. 남겨 두면 되돌린 속도를
    // 다음 평가가 다시 낮춘다.
    const uint32 forgiven = loss_.ForgiveSinceMark();
    const uint32 before = rate_.BytesPerSecond();
    if (!wasCongested_) {
        NoteRateChange(rate_.Restore(provenRate_), before);
    }

    if (forgiven != 0) {
        AddEvent(NetConnectionEventKind::LossForgiven, forgiven, rate_.BytesPerSecond());
    }
}

void NetConnection::StartMeasuring(bool keepsConfirmations) noexcept {
    if (startsWithoutSample_ < NetAckMaxStartsWithoutSample) {
        ++startsWithoutSample_;
        ledger_.StartMeasuring(keepsConfirmations);
    }
}

void NetConnection::NoteStall() noexcept {
    history_.NoteStall();
    StartMeasuring(false);
}

void NetConnection::StoreCloseText(StringView text) noexcept {
    closeTextBytes_ = 0;
    if (!text.IsValidUtf8()) {
        return;
    }

    const usize count = TruncatedByteCount(text, NetMaxCloseTextBytes);
    for (usize index = 0; index < count; ++index) {
        // 상대가 고른 글이 로그 줄을 나누거나 terminal을 건드리지 못하게 한다.
        const uint8 value = static_cast<uint8>(text.Data()[index]);
        const bool isControl = value < 0x20 || value == 0x7F;
        closeText_[index] = isControl ? ' ' : static_cast<char>(value);
    }

    closeTextBytes_ = static_cast<uint8>(count);
}

void NetConnection::FinishClose() noexcept {
    // 위 계층이 붙잡은 것을 놓도록 남은 항목의 결말을 알린다.
    dropping_ = true;
    ledger_.DropAll(*this);
    SetState(NetConnectionState::Closed);
}

void NetConnection::FinishLater(NetCloseReason reason) noexcept {
    if (state_ != NetConnectionState::Closing) {
        closeReason_ = reason;
        closeTextBytes_ = 0;
    }

    isFinishing_ = true;
}

void NetConnection::ReportViolation(NetViolation violation, uint32 detail) noexcept {
    stats_.Add(StatConnViolations);
    AddEvent(NetConnectionEventKind::Violation, static_cast<uint32>(violation), detail);
    if (nowNs_ >= violationStartNs_ + NetMsToNs(settings_.violationWindowMs)) {
        violationStartNs_ = nowNs_;
        violationCount_ = 0;
    }

    if (++violationCount_ > settings_.maxViolations) {
        Close(NetCloseReason::ProtocolViolation);
    }
}

NetConnection::OpenResult NetConnection::OpenDatagram(Span<const uint8> datagram,
                                                      NetStatBlock& lane, Span<uint8> body,
                                                      usize& bodyBytes) noexcept {
    const uint64 number = LoadLittleEndian<uint64>(datagram.Data() + NetTransportCounterOffset);
    const Span<const uint8> header(datagram.Data(), NetTransportHeaderBytes);
    const Span<const uint8> sealed(datagram.Data() + NetTransportHeaderBytes,
                                   datagram.Size() - NetTransportHeaderBytes);
    const bool timed =
        lane.Detail() >= NetStatDetailed && ++cryptoSamples_ % CryptoSampleInterval == 0;
    const uint64 begin = timed ? platform::MonotonicNanoseconds() : 0;
    const uint64 failures = session_.receive.AuthenticationFailures();
    auto opened = session_.receive.TryOpen(number, header, sealed, body);
    if (timed) {
        lane.Record(StatCryptoOpenNs,
                    static_cast<double>(platform::MonotonicNanoseconds() - begin));
    }

    if (opened) {
        bodyBytes = opened.Value();
        return OpenResult::Accepted;
    }

    // 창에서 거부한 것은 복호를 시도하지 않았으므로 실패 수가 그대로다.
    if (session_.receive.AuthenticationFailures() == failures) {
        lane.Add(StatCryptoReplayRejected);
        stats_.Add(StatPacketDuplicate);
    } else {
        // 위조 패킷으로 남의 연결을 끊지 못하게 세기만 한다.
        lane.Add(StatCryptoOpenFailed);
        stats_.Add(StatConnOpenFailed);
    }

    return OpenResult::Rejected;
}

bool NetConnection::AdmitReceive(usize datagramBytes, uint64 receiveNs, uint64 nowNs) noexcept {
    nowNs_ = nowNs;
    if (!accepted_) {
        return true;
    }

    if (receiveNs >= receiveWindowNs_ + ConnectionNanosecondsPerSecond) {
        // 한 구간을 통째로 건너뛰었으면 이어진 것이 아니다.
        const bool adjacent = receiveNs < receiveWindowNs_ + ConnectionNanosecondsPerSecond * 2;
        limitedSeconds_ = windowLimited_ && adjacent ? limitedSeconds_ + 1 : 0;
        receiveWindowNs_ = receiveNs;
        windowPackets_ = 0;
        windowBytes_ = 0;
        windowLimited_ = false;
        if (limitedSeconds_ >= settings_.floodSeconds) {
            Close(NetCloseReason::Flood);
            return false;
        }
    }

    ++windowPackets_;
    windowBytes_ += static_cast<uint32>(datagramBytes);
    if (windowPackets_ <= settings_.maxReceivePackets &&
        windowBytes_ <= settings_.maxReceiveBytes) {
        return true;
    }

    if (!windowLimited_) {
        windowLimited_ = true;
        AddEvent(NetConnectionEventKind::ReceiveLimited, windowPackets_);
    }

    stats_.Add(StatConnRecvLimitDropped);
    return false;
}

void NetConnection::ProcessPacket(const NetReceivedPacket& packet, uint64 nowNs,
                                  NetTick tick) noexcept {
    nowNs_ = nowNs;
    tick_ = tick;
    receiveAddress_ = packet.address;
    if (!history_.TryBegin(packet.number)) {
        stats_.Add(StatPacketLate);
        // 상대는 ACK를 부르는 패킷만 손실로 센다. 나머지까지 알리면 진짜 손실이 가려진다.
        if (IsBodyAckEliciting(Span<const uint8>(packet.body, packet.bodyBytes))) {
            history_.CountLate();
        }

        return;
    }

    if (unstable_) {
        unstable_ = false;
        AddEvent(NetConnectionEventKind::Stable, ToWholeMilliseconds(silenceNs_));
        client_->OnStabilityChanged(*this, false);
    }

    lastReceiveNs_ = packet.receiveNs;
    silenceNs_ = 0;
    heard_ = true;
    stats_.Add(StatPacketRecv);
    stats_.Add(StatPacketRecvBytes, packet.datagramBytes);
    receivedWindow_.Add(packet.receiveNs, packet.datagramBytes);
    const Span<const uint8> body(packet.body, packet.bodyBytes);
    if (capture_.IsEnabled()) {
        NetCapturedPacket captured;
        captured.timeNs = packet.receiveNs;
        captured.number = packet.number;
        captured.tick = tick.ToWire();
        captured.connection = id_;
        captured.datagramBytes = static_cast<uint16>(packet.datagramBytes);
        captured.direction = NetCaptureDirection::Received;
        captured.isGuarded = !keepsCapturedMessages_;
        captured.body = body;
        capture_.Add(captured);
    }

    // 위에서 부른 계층이 연결을 닫았을 수 있다.
    if (state_ != NetConnectionState::Open) {
        return;
    }

    if (!(packet.address == remote_)) {
        ObserveAddress(packet);
    }

    bool eliciting = false;
    if (ReadBody(body, packet.receiveNs, eliciting)) {
        retryRun_ = 0;
        history_.Confirm(packet.number, packet.receiveNs, eliciting);
        // 서버가 보낸 것은 내 receiverIndex를 알아야 만들 수 있다.
        peerConfirmed_ = true;
    }
}

bool NetConnection::IsBodyAckEliciting(Span<const uint8> body) noexcept {
    NetFrameReader frames(body);
    NetFrameView frame;
    while (frames.Next(frame)) {
        if (IsAckEliciting(frame.kind)) {
            return true;
        }
    }

    return false;
}

bool NetConnection::ReadBody(Span<const uint8> body, uint64 receiveNs, bool& eliciting) noexcept {
    NetFrameReader frames(body);
    NetFrameView frame;
    while (frames.Next(frame)) {
        eliciting = eliciting || IsAckEliciting(frame.kind);
        if (frame.kind == NetFrameKind::Message) {
            if (!HandleMessage(frame.content)) {
                return false;
            }
        } else if (HasFrameLength(frame.kind)) {
            NetBitReader content(frame.content);
            const NetFrameOutcome outcome = client_->OnFrame(*this, frame.kind, content);
            if (outcome == NetFrameOutcome::Retry) {
                CountRetry();
                return false;
            }

            if (outcome == NetFrameOutcome::Rejected || content.HasFailed()) {
                ReportViolation(NetViolation::ClientRejected, static_cast<uint32>(frame.kind));
                return false;
            }
        } else if (!HandleControlFrame(frame, receiveNs)) {
            return false;
        }

        // 위 계층이나 Close frame이 연결을 닫았으면 나머지는 뜻이 없다.
        if (state_ != NetConnectionState::Open) {
            return true;
        }
    }

    if (frames.HasFailed()) {
        ReportViolation(frames.HasUnknownKind() ? NetViolation::UnknownFrame
                                                : NetViolation::MalformedFrame,
                        static_cast<uint32>(frame.kind));
        return false;
    }

    return true;
}

bool NetConnection::HandleMessage(Span<const uint8> content) noexcept {
    NetBitReader reader(content);
    const NetReliableOutcome outcome = reliable_.Receive(reader);
    if (outcome == NetReliableOutcome::Invalid) {
        ReportViolation(NetViolation::InvalidMessage, static_cast<uint32>(content.Size()));
        return false;
    }

    if (outcome == NetReliableOutcome::OutOfMemory) {
        // ACK하지 않으면 상대가 다시 보낸다.
        CountRetry();
        return false;
    }

    while (state_ == NetConnectionState::Open) {
        const Span<const uint8> message = reliable_.PeekReady();
        if (message.IsEmpty()) {
            break;
        }

        const NetFrameOutcome taken = client_->OnMessage(*this, message);
        if (taken == NetFrameOutcome::Retry) {
            // 이 패킷을 ACK하지 않으므로 상대가 조각을 다시 보내고, 그때 다시 준다.
            CountRetry();
            return false;
        }

        if (taken == NetFrameOutcome::Rejected) {
            // 순서가 있는 흐름이라 건너뛸 수 없고, 다시 받아도 같다.
            ReportViolation(NetViolation::ClientRejected,
                            static_cast<uint32>(NetFrameKind::Message));
            Close(NetCloseReason::ProtocolViolation);
            return false;
        }

        reliable_.PopReady();
        stats_.Add(StatReliableDelivered);
    }

    return true;
}

void NetConnection::CountRetry() noexcept {
    stats_.Add(StatConnRecvRetried);
    // 상대에게는 손실로만 보이므로 여기서 알리지 않으면 까닭을 찾을 수 없다.
    if (++retryRun_ == RetriesBeforeWarning) {
        Log::Warning(LogNetConn,
                     "Connection {Id} could not take {Count} packets in a row. Memory is short, or "
                     "the queue of the layer that reads them stays full",
                     id_, retryRun_);
    }
}

void NetConnection::ObserveAddress(const NetReceivedPacket& packet) noexcept {
    if (!candidate_.IsCandidate(packet.address)) {
        const uint64 nonce = MakeNonce();
        if (nonce == 0) {
            return;
        }

        candidate_.Begin(packet.address, nonce, nowNs_, watched_);
        AddEvent(NetConnectionEventKind::PathProbe);
    }

    candidate_.AddReceived(packet.datagramBytes);
}

void NetConnection::MoveTo(const NetAddress& address) noexcept {
    remote_ = address;
    // 다른 길이므로 잰 값이 맞지 않는다. 옛 주소로 보낸 것의 결말도 새 길의 값에 넣지 않는다.
    ledger_.StartMeasuring(false);
    lossRun_ = 0;
    rtt_.Reset();
    loss_.Reset();
    wasCongested_ = false;
    budget_.Reset();
    ResetRate(nowNs_);
    stats_.Add(StatPathMigrated);
    AddEvent(NetConnectionEventKind::PathChanged);
    Log::Info(LogNetConn, "Connection {Id} moved to another address of its peer", id_);
}

bool NetConnection::HandleControlFrame(const NetFrameView& frame, uint64 receiveNs) noexcept {
    switch (frame.kind) {
    case NetFrameKind::Ack:
        return HandleAck(frame.ack, receiveNs);
    case NetFrameKind::Open:
        // 연결할 때 받은 값과 같은 것이 거듭 온다. 클라이언트에게 오면 틀린 것이다.
        if (!accepted_ || frame.receiverIndex != remoteIndex_ ||
            frame.protocolVersion != NetProtocolVersion) {
            ReportViolation(NetViolation::ProtocolMismatch, frame.protocolVersion);
            return false;
        }

        return true;
    case NetFrameKind::Close:
        return HandleClose(frame);
    case NetFrameKind::Ping:
        // 난수 0은 keep-alive다. ACK로 충분하다.
        if (frame.nonce != 0) {
            pongNonce_ = frame.nonce;
            pongAddress_ = receiveAddress_;
            hasPong_ = true;
        }

        return true;
    default:
        // 바라지 않은 Pong은 늦게 온 것일 수 있어 위반이 아니다.
        if (candidate_.Accept(receiveAddress_, frame.nonce)) {
            MoveTo(receiveAddress_);
        }

        return true;
    }
}

bool NetConnection::HandleAck(const NetAckFrame& frame, uint64 receiveNs) noexcept {
    // 상대가 멈췄다 풀린 뒤의 첫 ACK다. 이것이 확인하는 것은 상대의 소켓에서 기다렸으므로 재는 데
    // 쓰지 않는다. 되돌리기는 확인을 처리하기 앞이다: 이 ACK가 드러내는 손실은 회선의 것이다.
    const bool hasPeerStalled =
        frame.stallCount != peerStallCount_ && startsWithoutSample_ < NetAckMaxStartsWithoutSample;
    peerStallCount_ = frame.stallCount;
    if (hasPeerStalled) {
        RestoreRate();
    }

    const NetAckResult result = ledger_.ProcessAck(frame, NextPacketNumber(), *this);
    if (result.outcome == NetAckOutcome::Invalid) {
        ReportViolation(NetViolation::InvalidAck, frame.largest);
        return false;
    }

    if (frame.late != 0) {
        loss_.AddLate(nowNs_, frame.late);
    }

    if (result.unknownCount != 0) {
        // 손실로 본 것이 도착했다. 손실률에서 뺀다. 상대가 멈춘 동안의 것은 이미 뺐다.
        stats_.Add(StatPacketAckUnknown, result.unknownCount);
        loss_.AddLate(nowNs_, hasPeerStalled ? 0 : result.lateCount);
    }

    if (result.hasConfirmedAck) {
        history_.ConfirmAck(result.confirmedAck);
    }

    const uint64 delayNs = uint64{frame.delayUs} * AckDelayNanosecondsPerMicrosecond;
    if (result.hasRttSample || result.unknownCount != 0) {
        rtt_.AddPeerDelay(delayNs, receiveNs);
    }

    if (!hasPeerStalled && result.hasRttSample && result.isSampleMeasured) {
        const uint64 before = rtt_.SmoothedNs();
        const uint64 elapsed =
            receiveNs > result.largestSentNs ? receiveNs - result.largestSentNs : 0;
        const uint64 sample = elapsed > delayNs ? elapsed - delayNs : elapsed;
        if (rtt_.HasSample() && sample > before * RttSpikeFactor &&
            sample - before > RttSpikeMinimumNs) {
            AddEvent(NetConnectionEventKind::RttSpike, ToWholeMilliseconds(sample),
                     ToWholeMilliseconds(before));
        }

        rtt_.AddSample(result.largestSentNs, receiveNs, delayNs);
        startsWithoutSample_ = 0;
        stats_.Set(StatConnAckDelayMs, ToMilliseconds(delayNs));
    }

    if (result.hasConfirmation && receiveNs > result.earliestSentNs) {
        rtt_.AddConfirmation(receiveNs - result.earliestSentNs, receiveNs);
    }

    if (result.isForgotten && !hasPeerStalled) {
        rtt_.AddForgottenArrival(receiveNs);
    }

    if (hasPeerStalled) {
        StartMeasuring(true);
    }

    if (result.hasNewlyConfirmed) {
        NoteProgress();
    }

    return true;
}

bool NetConnection::HandleClose(const NetFrameView& frame) noexcept {
    if (frame.closeText.Size() > NetMaxCloseTextBytes) {
        ReportViolation(NetViolation::MalformedFrame, static_cast<uint32>(NetFrameKind::Close));
        return false;
    }

    // 모르는 사유는 상대의 오류로 다룬다. 닫는다는 뜻은 분명하다.
    closeReason_ = frame.closeReason != 0 && frame.closeReason < NetCloseReasonCount
                       ? static_cast<NetCloseReason>(frame.closeReason)
                       : NetCloseReason::InternalError;
    StoreCloseText(
        StringView(reinterpret_cast<const char*>(frame.closeText.Data()), frame.closeText.Size()));
    closedByPeer_ = true;
    FinishClose();
    return true;
}

void NetConnection::OnPacketFate(const NetPacketFate& fate) noexcept {
    if (fate.eliciting && !dropping_ && !fate.isMeasured && !fate.delivered) {
        stats_.Add(StatPacketLost);
    }

    if (fate.eliciting && !dropping_ && fate.isMeasured) {
        if (fate.delivered) {
            loss_.AddDelivered(nowNs_);
            lossRun_ = 0;
        } else {
            stats_.Add(StatPacketLost);
            loss_.AddLost(nowNs_);
            if (++lossRun_ == LossBurstLength) {
                AddEvent(NetConnectionEventKind::LossBurst, lossRun_);
            }
        }
    }

    // 메시지의 도착을 알리다가 연결이 닫힐 수 있으므로 위 계층의 항목이 먼저다. Closed를 알린
    // 뒤에는 아무것도 알리지 않는다.
    NetPacketFate forwarded = fate;
    forwarded.items = ClientItems(fate.items);
    if (!forwarded.items.IsEmpty()) {
        client_->OnPacketFate(*this, forwarded);
    }

    for (const NetPacketItem& item : fate.items) {
        // 닫는 중이면 다시 보낼 일도 알릴 일도 없다.
        if (item.kind != NetPacketItemMessage || dropping_) {
            continue;
        }

        uint32 sequence = reliable_.OldestUnconfirmed();
        for (uint32 left = reliable_.OnFragmentFate(item, fate.delivered); left != 0 && !dropping_;
             --left) {
            client_->OnMessageDelivered(*this, sequence++);
        }
    }
}

void NetConnection::WatchSilence(uint64 nowNs) noexcept {
    const uint64 passed = nowNs > watchedNs_ ? nowNs - watchedNs_ : 0;
    watchedNs_ = nowNs;
    // 받은 것을 처리한 뒤의 첫 갱신이다. 그 앞의 시간은 받기 전에 지난 것이다.
    if (heard_) {
        heard_ = false;
        unreadNs_ = 0;
        return;
    }

    // 방금 지난 시간은 다음 갱신에서 더한다. 받기와 갱신 사이에서 멈췄으면 그동안 온 것이 아직
    // 소켓에 있으므로, 한 번 더 읽어 본 뒤에 센다.
    silenceNs_ += unreadNs_;
    unreadNs_ = math::Min(passed, MaxWatchedStepNs);
}

void NetConnection::UpdateTime(uint64 nowNs, uint64 readThroughNs, NetTick tick) noexcept {
    nowNs_ = nowNs;
    tick_ = tick;
    const uint64 lossDelay = rtt_.LossDelayNs(NetMsToNs(settings_.ackDelayMs));
    if (readThroughNs > lossDelay) {
        ledger_.ExpireBefore(readThroughNs - lossDelay, *this);
        if (state_ == NetConnectionState::Closed) {
            return;
        }
    }

    // 메모리가 없으면 다음에 다시 한다. 그동안 차면 결말을 알아야 하는 것을 싣지 않는다.
    (void)ledger_.TryGrowItems();
    WatchSilence(nowNs);
    if (settings_.timeoutMs != 0 && silenceNs_ >= NetMsToNs(settings_.timeoutMs)) {
        // 닫는 중이면 남은 Close를 마저 보낸다.
        if (state_ == NetConnectionState::Open) {
            FinishLater(NetCloseReason::Timeout);
        }

        return;
    }

    if (!unstable_ && silenceNs_ >= NetMsToNs(settings_.unstableAfterMs)) {
        unstable_ = true;
        unstableSecondsCounted_ = 0;
        AddEvent(NetConnectionEventKind::Unstable, ToWholeMilliseconds(silenceNs_));
        client_->OnStabilityChanged(*this, true);
    }

    if (unstable_) {
        const uint64 seconds = silenceNs_ / ConnectionNanosecondsPerSecond;
        stats_.Add(StatConnUnstableSeconds, seconds - unstableSecondsCounted_);
        unstableSecondsCounted_ = seconds;
    }

    if (closeAfterMessages_ && !hasCloseStart_) {
        closeStart_ = watched_;
        hasCloseStart_ = true;
    }

    if (closeAfterMessages_ && state_ == NetConnectionState::Open &&
        (reliable_.QueuedBytes() == 0 || watched_.NsSince(closeStart_) >= CloseFlushNs)) {
        Close(closeReason_, CloseText());
        return;
    }

    if (candidate_.TakeExpired(watched_)) {
        stats_.Add(StatPathProbeFailed);
        AddEvent(NetConnectionEventKind::PathProbeFailed);
    }

    UpdateRate(nowNs);
    PublishGauges(nowNs);
}

void NetConnection::PublishGauges(uint64 nowNs) noexcept {
    if (rtt_.HasSample()) {
        stats_.Set(StatConnRttMs, ToMilliseconds(rtt_.SmoothedNs()));
        stats_.Set(StatConnRttVarMs, ToMilliseconds(rtt_.VariationNs()));
        stats_.Set(StatConnRttMinMs, ToMilliseconds(rtt_.MinimumNs()));
    }

    stats_.Set(StatReliableQueuedBytes, static_cast<double>(reliable_.QueuedBytes()));
    stats_.Set(StatReliableReorderDepth, static_cast<double>(reliable_.HeldCount()));
    stats_.Set(StatConnLossPct, loss_.Percent(nowNs, NetLossWindow::ShortBuckets));
    stats_.Set(StatConnLossLongPct, loss_.Percent(nowNs, NetLossWindow::LongBuckets));
}

uint32 NetConnection::WriteControlFrames(NetPacketWriter& packet, uint64 nowNs) noexcept {
    uint32 optional = 0;
    if (!accepted_ && !peerConfirmed_) {
        // 첫 패킷이 사라져도 다음 것이 연결을 연다. 이것만으로는 간격마다 한 번 보낸다.
        optional = lastSendNs_ == 0 || nowNs >= lastSendNs_ + OpenRepeatNs ? 0 : 1;
        NetBitWriter& bits = packet.BeginFrame(NetFrameKind::Open);
        bits.WriteBits(localIndex_, NetReceiverIndexBits);
        bits.WriteBits(NetProtocolVersion, NetProtocolVersionBits);
        (void)packet.EndFrame();
    }

    if (hasPong_ && pongAddress_ == remote_) {
        packet.BeginFrame(NetFrameKind::Pong).WriteBits(pongNonce_, NetPingNonceBits);
        hasPong_ = !packet.EndFrame();
    }

    return optional;
}

void NetConnection::WriteClose(NetPacketWriter& packet) noexcept {
    NetBitWriter& bits = packet.BeginFrame(NetFrameKind::Close);
    bits.WriteBits(static_cast<uint8>(closeReason_), NetCloseReasonBits);
    bits.WriteBits(closeTextBytes_, NetCloseTextLengthBits);
    bits.WriteBytes(Span<const uint8>(reinterpret_cast<const uint8*>(closeText_), closeTextBytes_));
    (void)packet.EndFrame();
}

bool NetConnection::WriteContent(NetPacketWriter& packet, uint32 worker) noexcept {
    const bool isWhole = client_->WantsWholePacket(*this);
    bool hasMore = isWhole && client_->WriteFrames(*this, packet, worker);
    // 큰 메시지가 나머지를 굶기지 않도록 먼저 자기 몫만큼만 쓴다.
    uint32 written = packet.BytesOf(NetFrameKind::Message);
    while (budget_.CanSendMessages() && reliable_.WriteNext(packet, stats_)) {
        const uint32 total = packet.BytesOf(NetFrameKind::Message);
        budget_.SpendMessages(total - written);
        written = total;
    }

    if (!isWhole) {
        hasMore = client_->WriteFrames(*this, packet, worker);
    }

    if (hasMore) {
        return true;
    }

    // 다른 보낼 것이 없으면 남은 자리는 몫과 무관하다.
    while (reliable_.WriteNext(packet, stats_)) {
    }

    return reliable_.HasPending();
}

void NetConnection::BuildPackets(uint32 worker, bool isDetailed) noexcept {
    claim_.Take("Two jobs of one send built the packets of the same connection");
    const bool isBuilt =
        state_ == NetConnectionState::Open || state_ == NetConnectionState::Closing;
    if (!isBuilt || isFinishing_) {
        return;
    }

    for (uint32 path = 0; path < PathPacketsPerSend && state_ == NetConnectionState::Open &&
                          !isFinishing_ && BuildPathPacket(isDetailed);
         ++path) {
    }

    uint32 count = 0;
    bool more = true;
    while (more && !isFinishing_ && count < settings_.maxPacketsPerSend &&
           BuildPacket(worker, isDetailed, more)) {
        ++count;
    }

    FinishSend();
    stats_.Record(StatPacketPerTick, count);
}

Span<uint8> NetConnection::NextDatagram() noexcept {
    ROCKS_ASSERT(sealedCount_ < sealed_.Size());
    return Span<uint8>(sealedBytes_.Data() + usize{sealedCount_} * NetMaxDatagramBytes,
                       NetMaxDatagramBytes);
}

void NetConnection::FinishSend() noexcept {
    if (state_ != NetConnectionState::Open) {
        return;
    }

    if (reliable_.IsWindowFull()) {
        stats_.Add(StatReliableWindowFull);
    }

    sendLimited_ = !budget_.CanSend() && (hasUnsent_ || reliable_.HasPending());
    if (sendLimited_) {
        stats_.Add(StatBudgetExhaustedTicks);
        stats_.Add(StatBudgetDeferredBytes, reliable_.PendingBytes());
    }
}

bool NetConnection::BuildPathPacket(bool isDetailed) noexcept {
    // 결말을 적을 자리가 없으면 다음 송신으로 미룬다.
    if (session_.send.IsExhausted() || !ledger_.CanSend(session_.send.NextCounter(), 0)) {
        return false;
    }

    NetAddress target;
    NetFrameKind kind = NetFrameKind::Pong;
    uint64 nonce = pongNonce_;
    // 확인하지 않은 주소이므로 답도 거기서 받은 byte 안에서만 보낸다. 모자라면 버린다.
    const bool wantsPong = hasPong_ && !(pongAddress_ == remote_);
    hasPong_ = hasPong_ && !wantsPong;
    if (wantsPong && candidate_.TrySpend(pongAddress_, PathPacketBytes)) {
        target = pongAddress_;
    } else if (candidate_.TakeProbe(nowNs_, PathPacketBytes)) {
        kind = NetFrameKind::Ping;
        nonce = candidate_.Nonce();
        target = candidate_.Address();
    } else {
        return false;
    }

    NetPacketWriter packet(
        Span<uint8>(NextDatagram().Data() + NetTransportHeaderBytes, NetMaxBodyBytes), 0);
    packet.BeginFrame(kind).WriteBits(nonce, NetPingNonceBits);
    (void)packet.EndFrame();
    // 확인되지 않은 길의 손실은 이 연결의 손실률과 왕복 시간에 넣지 않는다.
    return SealPacket(packet, target, {.isDetailed = isDetailed});
}

bool NetConnection::SealPacket(const NetPacketWriter& packet, const NetAddress& target,
                               const SealOptions& options) noexcept {
    const Span<uint8> datagram = NextDatagram();
    const uint64 number = session_.send.NextCounter();
    const Span<const uint8> body = packet.Body();
    datagram[0] = static_cast<uint8>(NetDatagramKind::Transport);
    StoreLittleEndian<uint32>(datagram.Data() + NetTransportIndexOffset, remoteIndex_);
    StoreLittleEndian<uint64>(datagram.Data() + NetTransportCounterOffset, number);
    const usize datagramBytes = NetTransportHeaderBytes + body.Size() + crypto::DatagramTagBytes;
    if (capture_.IsEnabled()) {
        NetCapturedPacket captured;
        captured.timeNs = nowNs_;
        captured.number = number;
        captured.tick = tick_.ToWire();
        captured.connection = id_;
        captured.datagramBytes = static_cast<uint16>(datagramBytes);
        captured.direction = NetCaptureDirection::Sent;
        captured.body = body;
        if (options.hasNotes) {
            captured.notes = notes_.View();
            captured.isNotesCut = notes_.IsCut();
        }

        capture_.Add(captured, captured.notes.IsEmpty() ? nullptr : captureNames_);
    }

    // 봉인하지 못해도 쓴 항목의 결말은 온다. 그때는 연결이 끝나며 잃은 것으로 알린다.
    if (options.shouldRecord) {
        NetSendLedger::Packet record;
        record.number = number;
        record.sentNs = nowNs_; // 소켓에 낼 때 고친다
        record.datagramBytes = static_cast<uint32>(datagramBytes);
        record.eliciting = options.eliciting;
        record.hasAck = options.hasAck;
        record.ackLargest = options.hasAck ? history_.Largest() : 0;
        ledger_.Record(record, packet.Items());
    }

    const bool timed = options.isDetailed && ++cryptoSamples_ % CryptoSampleInterval == 0;
    const uint64 begin = timed ? platform::MonotonicNanoseconds() : 0;
    // 같은 자리에서 봉인한다.
    auto sealed =
        session_.send.TrySeal(Span<const uint8>(datagram.Data(), NetTransportHeaderBytes), body,
                              Span<uint8>(datagram.Data() + NetTransportHeaderBytes,
                                          datagram.Size() - NetTransportHeaderBytes));
    if (!sealed) {
        FinishLater(NetCloseReason::InternalError);
        return false;
    }

    ROCKS_ASSERT(sealed.Value() == number);
    nextNumber_.Store<platform::MemoryOrder::Release>(number + 1);
    if (timed) {
        sealSampleNs_ = platform::MonotonicNanoseconds() - begin;
    }

    if (options.hasAck) {
        history_.MarkAcked();
    }

    const usize overhead =
        remote_.Kind() == NetAddressKind::Ipv6 ? NetIpv6OverheadBytes : NetIpv4OverheadBytes;
    budget_.Spend(datagramBytes + overhead);
    stats_.Add(StatBudgetUsedBytes, datagramBytes + overhead);
    stats_.Add(StatPacketSent);
    stats_.Add(StatPacketSentBytes, datagramBytes);
    sentWindow_.Add(nowNs_, datagramBytes);
    stats_.Record(StatPacketSize, static_cast<double>(datagramBytes));
    if (stats_.Detail() >= NetStatDetailed) {
        for (uint8 value = 1; value < NetFrameKindCount; ++value) {
            const NetFrameKind kind = static_cast<NetFrameKind>(value);
            if (packet.CountOf(kind) != 0) {
                stats_.Add(NetFrameBytesStat(kind), packet.BytesOf(kind));
                stats_.Add(NetFrameCountStat(kind), packet.CountOf(kind));
            }
        }
    }

    SealedDatagram& entry = sealed_[sealedCount_++];
    entry.datagram.address = target;
    entry.datagram.bytes = Span<const uint8>(datagram.Data(), datagramBytes);
    entry.number = number;
    return true;
}

usize NetConnection::SealLanePing(uint32 remoteIndex, Span<uint8> datagram) noexcept {
    ROCKS_ASSERT(datagram.Size() >= LanePingBytes);
    if (session_.send.IsExhausted()) {
        return 0;
    }

    const uint64 number = session_.send.NextCounter();
    datagram[0] = static_cast<uint8>(NetDatagramKind::Transport);
    StoreLittleEndian<uint32>(datagram.Data() + NetTransportIndexOffset, remoteIndex);
    StoreLittleEndian<uint64>(datagram.Data() + NetTransportCounterOffset, number);
    // 난수가 0이면 keep-alive다.
    constexpr uint8 Body[LanePingBodyBytes] = {static_cast<uint8>(NetFrameKind::Ping)};
    auto sealed = session_.send.TrySeal(Span<const uint8>(datagram.Data(), NetTransportHeaderBytes),
                                        Span<const uint8>(Body),
                                        Span<uint8>(datagram.Data() + NetTransportHeaderBytes,
                                                    datagram.Size() - NetTransportHeaderBytes));
    if (!sealed) {
        return 0; // 게임 스레드의 다음 봉인이 같은 까닭으로 연결을 끝낸다
    }

    nextNumber_.Store<platform::MemoryOrder::Release>(number + 1);
    return LanePingBytes;
}

uint32 NetConnection::CollectLanePings(uint64 nowNs, uint64 stallNs) noexcept {
    const uint32 count = lanePingCount_;
    if (count == 0) {
        return 0;
    }

    lanePingCount_ = 0;
    stats_.Add(StatPacketSent, count);
    stats_.Add(StatPacketSentBytes, uint64{count} * LanePingBytes);
    if (stallNs >= NetLoggedStallNs) {
        nowNs_ = math::Max(nowNs_, nowNs);
        AddEvent(NetConnectionEventKind::KeptAlive, ToWholeMilliseconds(stallNs), count);
    }

    return count;
}

bool NetConnection::BuildPacket(uint32 worker, bool isDetailed, bool& more) noexcept {
    more = false;
    if (session_.send.IsExhausted()) {
        FinishLater(NetCloseReason::InternalError);
        return false;
    }

    const uint64 number = session_.send.NextCounter();
    // 장부가 차면 결말을 알아야 하는 것을 싣지 않는다. ACK와 닫기는 계속 보낸다.
    const bool canRecord = ledger_.CanSend(number, 0);
    const bool full = !canRecord || ledger_.FreeItemCount() == 0;
    if (full) {
        stats_.Add(StatPacketRecordPoolFull);
        if (!recordsFull_) {
            AddEvent(NetConnectionEventKind::RecordsFull, ledger_.InFlightCount());
        }
    }

    recordsFull_ = full;
    NetPacketWriter packet(
        Span<uint8>(NextDatagram().Data() + NetTransportHeaderBytes, NetMaxBodyBytes),
        canRecord ? ledger_.FreeItemCount() : 0);
    if (writesNotes_) {
        notes_.Clear();
        packet.SetNotes(&notes_);
    }

    const bool hasAck = history_.HasReceived();
    if (hasAck) {
        packet.BeginFrame(NetFrameKind::Ack);
        history_.MakeAck(nowNs_).Write(packet.Bits());
        (void)packet.EndFrame();
    }

    // 이만큼만 있으면 보낼 까닭이 없는 frame 수다.
    uint32 optionalFrames = packet.FrameCount();
    const bool closing = state_ == NetConnectionState::Closing;
    if (closing) {
        WriteClose(packet);
    } else if (canRecord) {
        optionalFrames += WriteControlFrames(packet, nowNs_);
        // 예산이 없으면 확인·ACK·keep-alive만 나간다.
        if (budget_.CanSend()) {
            hasUnsent_ = WriteContent(packet, worker);
            more = hasUnsent_;
        }

        if (packet.FrameCount() == optionalFrames &&
            nowNs_ >= lastSendNs_ + NetMsToNs(settings_.keepAliveMs)) {
            packet.BeginFrame(NetFrameKind::Ping).WriteBits(0, NetPingNonceBits);
            (void)packet.EndFrame();
        }
    }

    // 다음 송신까지 두면 약속한 지연을 넘길 ACK는 지금 보낸다.
    if (packet.FrameCount() == optionalFrames &&
        !history_.IsAckDue(nowNs_ + budget_.IntervalNs(), NetMsToNs(settings_.ackDelayMs))) {
        more = false;
        return false;
    }

    if (!SealPacket(packet, remote_,
                    {.hasAck = hasAck,
                     .eliciting = packet.HasElicitingFrame(),
                     .shouldRecord = canRecord,
                     .isDetailed = isDetailed,
                     .hasNotes = writesNotes_})) {
        more = false;
        return false;
    }

    // 다른 주소로 보낸 확인 패킷은 여기에 들지 않는다. 지금 주소의 keep-alive를 미루지 않는다.
    lastSendNs_ = nowNs_;
    if (closing && ++closeSends_ >= CloseSendCount) {
        FinishLater(closeReason_);
    }

    return true;
}

} // namespace rocks::net
