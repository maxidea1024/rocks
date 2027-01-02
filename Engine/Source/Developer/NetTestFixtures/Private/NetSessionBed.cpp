#include <NetTestFixtures/NetSessionBed.h>

#include <Base/Compiler.h>
#include <Core/Move.h>
#include <Crypto/KeyId.h>
#include <NetBase/NetMemory.h>
#include <NetSession/NetSessionStats.h>
#include <NetSocket/NetConditionSimulator.h>
#include <NetTransport/NetTransportStats.h>

namespace rocks::net {
namespace {

constexpr uint64 SessionBedNanosecondsPerSecond = 1'000'000'000;

} // namespace

NetSessionBed::NetSessionBed() noexcept : clients_(NetAllocator()) {
}

NetSessionBed::~NetSessionBed() noexcept = default;

Result<void> NetSessionBed::TryInitialize(NetSessionBedDesc desc,
                                          NetSessionServerHandler& handler) noexcept {
    if (auto registered = TryRegisterNetTransportStats(); !registered) {
        return registered;
    }

    if (auto registered = TryRegisterNetSessionStats(); !registered) {
        return registered;
    }

    if (auto ready = network_.TryInitialize(NetMemoryNetworkDesc{}); !ready) {
        return ready;
    }

    auto keyId = crypto::TryNewKeyId();
    if (!keyId) {
        return Result<void>::Failure(keyId.Error());
    }

    auto key = crypto::ChannelServerKey::TryGenerate(keyId.Value());
    if (!key) {
        return Result<void>::Failure(key.Error());
    }

    tickRate_ = desc.server.tickRate;
    seed_ = desc.seed;
    conditions_ = desc.conditions;
    startNs_ = network_.NowNs();
    desc.server.endpoint.serverKey = Move(key.Value());
    desc.server.endpoint.socket.memoryNetwork = &network_;
    desc.server.endpoint.stats.role = NetStatRole::Server;
    return server_.TryInitialize(Move(desc.server), handler);
}

Result<NetSessionClient*> NetSessionBed::TryJoin(NetSessionClientDesc desc,
                                                 NetSessionClientHandler& handler) noexcept {
    auto client = UniquePtr<Client>::TryMake(NetAllocator());
    if (!client) {
        return Result<NetSessionClient*>::Failure(client.Error());
    }

    desc.endpoint.socket.memoryNetwork = &network_;
    desc.endpoint.stats.role = NetStatRole::Client;
    desc.address = server_.Endpoint().LocalAddress();
    desc.serverPublicKey = server_.Endpoint().PublicKey();
    NetSessionClient* session = &client.Value()->session;
    if (auto started = session->TryConnect(Move(desc), handler); !started) {
        return Result<NetSessionClient*>::Failure(started.Error());
    }

#if ROCKS_WITH_NET_SIMULATION
    NetConditionSimulator& simulator = *session->Endpoint().Simulator();
    simulator.SetSeed(seed_ + clients_.Size());
    simulator.SetConditions(conditions_);
#endif
    if (auto added = clients_.TryPushBack(Move(client.Value())); !added) {
        return Result<NetSessionClient*>::Failure(added.Error());
    }

    return Result<NetSessionClient*>::Success(session);
}

void NetSessionBed::SetStalled(const NetSessionClient& client, bool stalled) noexcept {
    for (UniquePtr<Client>& entry : clients_) {
        entry->stalled = &entry->session == &client ? stalled : entry->stalled;
    }
}

void NetSessionBed::Step() noexcept {
    (void)server_.Receive(tick_);
    for (UniquePtr<Client>& client : clients_) {
        if (!client->stalled) {
            (void)client->session.Receive(tick_);
        }
    }

    (void)server_.Send(tick_);
    for (UniquePtr<Client>& client : clients_) {
        if (!client->stalled) {
            (void)client->session.Send(tick_);
        }
    }

    EndTick();
}

void NetSessionBed::StallServer(uint32 ticks) noexcept {
    for (uint32 tick = 0; tick < ticks; ++tick) {
        for (UniquePtr<Client>& client : clients_) {
            if (!client->stalled) {
                (void)client->session.Receive(tick_);
                (void)client->session.Send(tick_);
            }
        }

        EndTick();
    }
}

void NetSessionBed::EndTick() noexcept {
    ++tick_;
    network_.SetTime(startNs_ + (tick_.value - 1) * SessionBedNanosecondsPerSecond / tickRate_);
}

} // namespace rocks::net
