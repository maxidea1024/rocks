#include <NetTestFixtures/NetTestBed.h>

#include <Base/Compiler.h>
#include <NetBase/NetMemory.h>
#include <NetSocket/NetConditionSimulator.h>
#include <NetSocket/NetSocketStats.h>

namespace rocks::net {
namespace {

constexpr uint64 TestBedNanosecondsPerSecond = 1'000'000'000;

} // namespace

NetTestBed::NetTestBed() noexcept : endpoints_(NetAllocator()) {
}

NetTestBed::~NetTestBed() noexcept = default;

Result<void> NetTestBed::TryInitialize(const NetTestBedDesc& desc) noexcept {
    if (desc.tickRate == 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto registered = TryRegisterNetSocketStats(); !registered) {
        return registered;
    }

    if (auto ready = network_.TryInitialize(NetMemoryNetworkDesc{}); !ready) {
        return ready;
    }

    tickRate_ = desc.tickRate;
    startNs_ = network_.NowNs();
    for (uint32 index = 0; index <= desc.clientCount; ++index) {
        NetTestEndpoint* endpoint = nullptr;
        if (auto added = TryAddEndpoint(endpoint); !added) {
            return added;
        }

#if ROCKS_WITH_NET_SIMULATION
        if (index != 0) {
            NetConditionSimulator& simulator = *endpoint->socket.Simulator();
            simulator.SetSeed(desc.seed + index);
            simulator.SetConditions(desc.conditions);
        }
#endif
    }

    return Result<void>::Success();
}

Result<void> NetTestBed::TryAddEndpoint(NetTestEndpoint*& added) noexcept {
    NetSocketDesc desc;
    desc.memoryNetwork = &network_;
    auto socket = NetSocket::TryOpen(desc);
    if (!socket) {
        return Result<void>::Failure(socket.Error());
    }

    auto endpoint = UniquePtr<NetTestEndpoint>::TryMake(NetAllocator(), Move(socket.Value()));
    if (!endpoint) {
        return Result<void>::Failure(endpoint.Error());
    }

    if (auto ready = endpoint.Value()->stats.TryInitialize(NetStatScope::Lane); !ready) {
        return ready;
    }

    added = endpoint.Value().Get();
    return endpoints_.TryPushBack(Move(endpoint.Value()));
}

void NetTestBed::Step() noexcept {
    ++tick_;
    network_.SetTime(startNs_ + (tick_.value - 1) * TestBedNanosecondsPerSecond / tickRate_);
}

} // namespace rocks::net
