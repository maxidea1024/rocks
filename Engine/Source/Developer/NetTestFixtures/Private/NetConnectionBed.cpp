#include <NetTestFixtures/NetConnectionBed.h>

#include <Base/Compiler.h>
#include <Core/Move.h>
#include <Crypto/KeyId.h>
#include <NetBase/NetMemory.h>
#include <NetSocket/NetConditionSimulator.h>
#include <NetTransport/NetTransportStats.h>

namespace rocks::net {
namespace {

constexpr uint64 ConnectionBedNanosecondsPerSecond = 1'000'000'000;

} // namespace

NetConnectionBed::NetConnectionBed() noexcept : endpoints_(NetAllocator()) {
}

NetConnectionBed::~NetConnectionBed() noexcept = default;

Result<void> NetConnectionBed::TryInitialize(const NetConnectionBedDesc& desc,
                                             NetConnectionClient& server,
                                             NetConnectionClient& client) noexcept {
    if (desc.tickRate == 0 || desc.serverInterval == 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto registered = TryRegisterNetTransportStats(); !registered) {
        return registered;
    }

    if (auto ready = network_.TryInitialize(NetMemoryNetworkDesc{}); !ready) {
        return ready;
    }

    tickRate_ = desc.tickRate;
    serverInterval_ = desc.serverInterval;
    hasLanes_ = desc.receiveMode == NetReceiveMode::Lane;
    startNs_ = network_.NowNs();
    for (uint32 index = 0; index <= desc.clientCount; ++index) {
        const bool isServer = index == 0;
        NetEndpointDesc endpointDesc;
        endpointDesc.socket.memoryNetwork = &network_;
        endpointDesc.connection = desc.connection;
        endpointDesc.handshake = desc.handshake;
        endpointDesc.maxConnections = desc.maxConnections;
        endpointDesc.receiveMode = desc.receiveMode;
        endpointDesc.receiveQueueCapacity = desc.receiveQueueCapacity;
        endpointDesc.stallPingMs = desc.stallPingMs;
        endpointDesc.stallLimitMs = desc.stallLimitMs;
        if (!isServer && desc.areClientsPatient) {
            endpointDesc.connection.timeoutMs = 0;
        }

        endpointDesc.stats.role = isServer ? NetStatRole::Server : NetStatRole::Client;
        if (isServer) {
            auto keyId = crypto::TryNewKeyId();
            if (!keyId) {
                return Result<void>::Failure(keyId.Error());
            }

            auto key = crypto::ChannelServerKey::TryGenerate(keyId.Value());
            if (!key) {
                return Result<void>::Failure(key.Error());
            }

            endpointDesc.serverKey = Move(key.Value());
        }

        auto endpoint = UniquePtr<NetEndpoint>::TryMake(NetAllocator());
        if (!endpoint) {
            return Result<void>::Failure(endpoint.Error());
        }

        if (auto ready =
                endpoint.Value()->TryInitialize(Move(endpointDesc), isServer ? server : client);
            !ready) {
            return ready;
        }

        if (hasLanes_) {
            endpoint.Value()->PauseReceiving();
        }

#if ROCKS_WITH_NET_SIMULATION
        if (!isServer) {
            NetConditionSimulator& simulator = *endpoint.Value()->Simulator();
            simulator.SetSeed(desc.seed + index);
            simulator.SetConditions(desc.conditions);
        }
#endif
        if (auto added = endpoints_.TryPushBack(Move(endpoint.Value())); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> NetConnectionBed::TryConnectAll() noexcept {
    for (uint32 index = 0; index < ClientCount(); ++index) {
        auto connected = Client(index).TryConnect(Server().LocalAddress(), Server().PublicKey());
        if (!connected) {
            return Result<void>::Failure(connected.Error());
        }
    }

    return Result<void>::Success();
}

NetConnection* NetConnectionBed::ClientConnection(uint32 index) noexcept {
    NetConnection* found = nullptr;
    Client(index).ForEachConnection([&](NetConnection& connection) noexcept {
        found = found == nullptr ? &connection : found;
    });
    return found;
}

void NetConnectionBed::Step() noexcept {
    const usize first = tick_.value % serverInterval_ == 0 ? 0 : 1;
    for (usize index = first; index < endpoints_.Size(); ++index) {
        ReadSocket(*endpoints_[index]);
        (void)endpoints_[index]->Receive(tick_);
    }

    for (usize index = first; index < endpoints_.Size(); ++index) {
        (void)endpoints_[index]->Send(tick_);
    }

    EndTick();
}

void NetConnectionBed::StallServer(uint32 ticks, bool isLaneAlive) noexcept {
    for (uint32 tick = 0; tick < ticks; ++tick) {
        for (usize index = 1; index < endpoints_.Size(); ++index) {
            ReadSocket(*endpoints_[index]);
            (void)endpoints_[index]->Receive(tick_);
            (void)endpoints_[index]->Send(tick_);
        }

        if (isLaneAlive) {
            ReadSocket(*endpoints_[0]);
        }

        EndTick();
    }
}

void NetConnectionBed::StallClients(uint32 ticks) noexcept {
    for (uint32 tick = 0; tick < ticks; ++tick) {
        if (tick_.value % serverInterval_ == 0) {
            ReadSocket(*endpoints_[0]);
            (void)endpoints_[0]->Receive(tick_);
            (void)endpoints_[0]->Send(tick_);
        }

        EndTick();
    }
}

void NetConnectionBed::ReadSocket(NetEndpoint& endpoint) noexcept {
    if (hasLanes_) {
        (void)endpoint.TryResumeReceiving();
        endpoint.PauseReceiving();
    }
}

void NetConnectionBed::EndTick() noexcept {
    ++tick_;
    network_.SetTime(startNs_ + (tick_.value - 1) * ConnectionBedNanosecondsPerSecond / tickRate_);
}

} // namespace rocks::net
