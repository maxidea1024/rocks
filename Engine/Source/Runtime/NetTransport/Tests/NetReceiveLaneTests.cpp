#include "../Private/NetReceiveLane.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <NetSocket/NetConditionSimulator.h>
#include <NetSocket/NetMemoryNetwork.h>
#include <NetSocket/NetSocketStats.h>
#include <NetTransport/NetTransportStats.h>
#include <Platform/Clock.h>
#include <Platform/Memory.h>
#include <Platform/Thread.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 소켓을 읽어 줄에 넣는 스레드다(Docs/Design/GameNetworking 7.52절). 스레드의 때에 기대지 않는다:
// 멈춰 세워 읽은 상태를 만들거나, 일어날 때까지 기다린다.
namespace rocks::net::test {
namespace net_receive_lane_tests_file {
namespace {

constexpr uint64 HangLimitMs = 60'000;

// 일어나야 할 일을 기다린다. 멈춘 시험이 끝나도록 한도를 둔다.
template <class Done>
bool WaitUntil(Done&& done) noexcept {
    const uint64 startMs = platform::MonotonicMilliseconds();
    while (!done()) {
        if (platform::MonotonicMilliseconds() - startMs > HangLimitMs) {
            return false;
        }

        platform::YieldThread();
    }

    return true;
}

bool SendNumber(NetSocket& from, const NetAddress& to, uint32 number,
                NetStatBlock& stats) noexcept {
    uint8 bytes[sizeof(uint32)];
    platform::MemoryCopy(bytes, &number, sizeof(number));
    const NetSendDatagram datagram{to, Span<const uint8>(bytes)};
    auto sent = from.TrySend(Span<const NetSendDatagram>(&datagram, 1), stats);
    return sent && sent.Value() == 1;
}

// 소켓 둘과, 한쪽을 읽는 lane이다. 보내는 것은 0부터의 번호다.
struct LaneBed {
    explicit LaneBed(Allocator& allocator) noexcept : lane(allocator) {
    }

    bool Open(const NetReceiveLaneDesc& desc, bool isOsSocket = false) noexcept {
        if (!TryRegisterNetTransportStats() || !network.TryInitialize({}) ||
            !lane.TryInitialize(desc)) {
            return false;
        }

        NetSocketDesc socketDesc;
        if (isOsSocket) {
            socketDesc.bindAddress = NetAddress::Ipv4Loopback(0);
        } else {
            socketDesc.memoryNetwork = &network;
        }

        auto from = NetSocket::TryOpen(socketDesc);
        auto to = NetSocket::TryOpen(socketDesc);
        if (!from || !to) {
            return false;
        }

        auto keptFrom = UniquePtr<NetSocket>::TryMake(system, Move(from.Value()));
        auto keptTo = UniquePtr<NetSocket>::TryMake(system, Move(to.Value()));
        if (!keptFrom || !keptTo) {
            return false;
        }

        sender = Move(keptFrom.Value());
        target = Move(keptTo.Value());
        return true;
    }

    bool Send(uint32 count) noexcept {
        for (uint32 index = 0; index < count; ++index) {
            if (!SendNumber(*sender, target->LocalAddress(), sent, stats)) {
                return false;
            }

            ++sent;
        }

        return true;
    }

    // 도는 lane이 보낸 것을 모두 넣을 때까지 기다려 꺼낸다.
    bool TakeAll() noexcept {
        return WaitUntil([this]() noexcept {
            (void)Take();
            return taken == sent;
        });
    }

    // 지금 와 있는 것을 lane에게 읽힌다.
    void Read() noexcept {
        REQUIRE(lane.Resume());
        lane.Pause();
    }

    uint32 Take(uint32 most = 1'000'000) noexcept {
        return lane.Drain(most, [this](const NetReceiveSlot& slot) noexcept {
            uint32 number = 0;
            CHECK(slot.byteCount == sizeof(number));
            platform::MemoryCopy(&number, slot.buffer.Data(), sizeof(number));
            CHECK(number == taken);
            CHECK(slot.address == sender->LocalAddress());
            ++taken;
        });
    }

    SystemAllocator system;
    NetMemoryNetwork network;
    UniquePtr<NetSocket> sender;
    UniquePtr<NetSocket> target;
    NetReceiveLane lane; // 소켓보다 먼저 없어진다
    NetStatBlock stats;
    uint32 sent = 0;
    uint32 taken = 0;
};

} // namespace

// 읽는 스레드가 바퀴마다 하는 다른 일이다. 답한 시간이 지나면 줄이 찼든 소켓이 조용하든 다시
// 부른다.
TEST(NetReceiveLane_RunsOtherWorkWhileItWaits) {
    struct Work {
        static Result<uint64> Run(void* context, NetStatBlock&) noexcept {
            Work& self = *static_cast<Work*>(context);
            self.calls.FetchAdd<platform::MemoryOrder::AcquireRelease>(1);
            return self.fails.Load<platform::MemoryOrder::Acquire>()
                       ? Result<uint64>::Failure(ErrorCode::IoError)
                       : Result<uint64>::Success(
                             self.waitNs.Load<platform::MemoryOrder::Acquire>());
        }

        platform::Atomic<uint32> calls{0};
        platform::Atomic<uint64> waitNs{1};
        platform::Atomic<bool> fails{false};
    };
    SystemAllocator system;
    Work work;
    LaneBed bed(system);
    REQUIRE(bed.Open({.slotCount = 8, .work = &Work::Run, .workContext = &work}));
    REQUIRE(bed.lane.TryStart(*bed.target));
    const auto keepsRunning = [&]() noexcept {
        const uint32 before = work.calls.Load<platform::MemoryOrder::Acquire>();
        return WaitUntil([&]() noexcept {
            return work.calls.Load<platform::MemoryOrder::Acquire>() > before + 5;
        });
    };
    CHECK(keepsRunning()); // 소켓이 조용하다
    REQUIRE(bed.Send(20));
    REQUIRE(
        WaitUntil([&]() noexcept { return bed.lane.Stats().Total(StatSocketRecvQueueFull) == 1; }));
    CHECK(keepsRunning()); // 줄이 찼다
    CHECK(bed.lane.Stats().Total(StatSocketRecvQueueFull) == 1);
    CHECK(bed.TakeAll());

    // 아주 긴 시간을 답해도 멈추라는 요청과 온 datagram에 깬다.
    work.waitNs.Store<platform::MemoryOrder::Release>(~uint64{0});
    CHECK(WaitUntil([&]() noexcept { return bed.Send(1) && bed.TakeAll(); }));
    bed.lane.Pause();
    // 멈춰 있어도 한 바퀴에 한 번은 부른다.
    const uint32 calls = work.calls.Load<platform::MemoryOrder::Acquire>();
    bed.Read();
    CHECK(work.calls.Load<platform::MemoryOrder::Acquire>() > calls);

    // 오류는 읽기의 오류와 같다.
    work.fails.Store<platform::MemoryOrder::Release>(true);
    bed.Read();
    CHECK(bed.lane.Error() == ErrorCode::IoError);
    work.fails.Store<platform::MemoryOrder::Release>(false);
    bed.lane.ForgetError();
    REQUIRE(bed.Send(3));
    bed.Read();
    CHECK((bed.lane.Error() == ErrorCode::None && bed.Take() == 3));

    // 스레드가 없으면 부르지 않는다.
    Work idle;
    LaneBed stepped(system);
    REQUIRE(stepped.Open(
        {.slotCount = 8, .isThreaded = false, .work = &Work::Run, .workContext = &idle}));
    REQUIRE(stepped.lane.TryStart(*stepped.target));
    stepped.lane.Step();
    CHECK(idle.calls.Load<platform::MemoryOrder::Acquire>() == 0);
}

// 조용한 소켓도 거듭 다시 본다. 다 읽은 때는 시한과 손실의 기준이다.
TEST(NetReceiveLane_QuietSocketsAreReadAgain) {
    SystemAllocator system;
    LaneBed bed(system);
    REQUIRE(bed.Open({.slotCount = 8}, true));
    REQUIRE(bed.lane.TryStart(*bed.target));
    for (uint32 round = 0; round < 3; ++round) {
        const uint64 beginNs = bed.target->NowNs();
        CHECK(WaitUntil([&]() noexcept { return bed.lane.ReadThroughNs() > beginNs; }));
    }
}

TEST(NetReceiveLane_AFullQueueStopsReadingAndLosesNothing) {
    for (const bool isThreaded : {true, false}) {
        SystemAllocator system;
        LaneBed bed(system);
        REQUIRE(bed.Open({.slotCount = 5, .isThreaded = isThreaded}));
        CHECK(bed.lane.SlotCount() == 8);
        REQUIRE(bed.lane.TryStart(*bed.target));
        bed.lane.Pause();
        REQUIRE(bed.Send(30));
        bed.Read();
        CHECK(bed.lane.Stats().Total(StatSocketRecvQueueFull) != 0);
        CHECK(bed.lane.Stats().Total(StatSocketRecvDatagrams) == 8);
        CHECK((bed.Take(3) == 3 && bed.Take() == 5));
        // 나머지는 소켓에 그대로 있다.
        for (const uint32 count : {8U, 8U, 6U, 0U}) {
            bed.Read();
            CHECK(bed.Take() == count);
        }

        CHECK(bed.taken == 30);
        CHECK(bed.lane.MissingSlotCount() == 0);
    }
}

// 일한 시간만 센다. 기다린 시간은 들지 않고, 게임 스레드가 읽는 방식에서는 세지 않는다.
TEST(NetReceiveLane_CountsTheTimeItWorks) {
    for (const bool isThreaded : {true, false}) {
        SystemAllocator system;
        LaneBed bed(system);
        REQUIRE(bed.Open({.slotCount = 64, .isThreaded = isThreaded}));
        const uint64 beginNs = platform::MonotonicNanoseconds();
        REQUIRE(bed.lane.TryStart(*bed.target));
        REQUIRE(bed.Send(40));
        bed.Read();
        const uint64 elapsedNs = platform::MonotonicNanoseconds() - beginNs;
        CHECK(bed.Take() == 40);
        const uint64 busyNs = bed.lane.Stats().Total(StatSocketLaneBusy);
        CHECK((isThreaded ? busyNs != 0 && busyNs <= elapsedNs : busyNs == 0));
    }
}

// 자리가 없어 기다리는 스레드는 자리가 돌아오면 이어 읽고, 소켓을 기다리는 스레드는 도착에 깬다.
TEST(NetReceiveLane_ReadsOnWhenSlotsComeBack) {
    SystemAllocator system;
    LaneBed bed(system);
    REQUIRE(bed.Open({.slotCount = 4}));
    REQUIRE(bed.lane.TryStart(*bed.target));
    for (uint32 round = 0; round < 50; ++round) {
        REQUIRE(bed.Send(40));
        REQUIRE(WaitUntil([&]() noexcept {
            (void)bed.Take();
            return bed.taken == bed.sent;
        }));
    }

    bed.lane.Pause();
    CHECK((bed.Take() == 0 && bed.lane.MissingSlotCount() == 0));
}

// 다시 돌리자마자 멈춰도, 그 앞에 와 있던 것은 줄에 있다.
TEST(NetReceiveLane_PausingLeavesNothingInTheSocket) {
    SystemAllocator system;
    LaneBed bed(system);
    REQUIRE(bed.Open({.slotCount = 256}));
    REQUIRE(bed.lane.TryStart(*bed.target));
    bed.lane.Pause();
    for (uint32 round = 0; round < 2'000; ++round) {
        const uint32 count = round * 7 % 150;
        REQUIRE(bed.Send(count));
        bed.Read();
        CHECK(!bed.lane.IsRunning());
        REQUIRE(bed.Take() == count);
    }

    // 도는 lane이 소켓이 빈 것을 막 본 때에 보내고 멈춘다.
    for (uint32 round = 0; round < 50'000; ++round) {
        REQUIRE(bed.lane.Resume());
        REQUIRE(bed.Send(1));
        bed.lane.Pause();
        REQUIRE(bed.Take() == 1);
    }

    // 거듭 부르면 아무 일도 하지 않는다.
    bed.lane.Pause();
    REQUIRE((bed.lane.Resume() && bed.lane.Resume()));
    CHECK(bed.lane.IsRunning());
    bed.lane.Stop();
    CHECK(bed.lane.MissingSlotCount() == 0);
}

// 꺼낸 자리는 처리하는 동안 덮이지 않는다.
TEST(NetReceiveLane_ASlotIsNotReusedWhileItIsHandled) {
    SystemAllocator system;
    LaneBed bed(system);
    REQUIRE(bed.Open({.slotCount = 2}));
    REQUIRE(bed.lane.TryStart(*bed.target));
    REQUIRE(bed.Send(40));
    uint32 expected = 0;
    REQUIRE(WaitUntil([&]() noexcept {
        (void)bed.lane.Drain(1, [&](const NetReceiveSlot& slot) noexcept {
            // lane이 빈 자리마다 읽을 틈을 준다.
            bed.lane.Pause();
            bed.Read();
            uint32 number = 0;
            platform::MemoryCopy(&number, slot.buffer.Data(), sizeof(number));
            CHECK(number == expected);
            ++expected;
            REQUIRE(bed.lane.Resume());
        });
        return expected == 40;
    }));
}

#if ROCKS_WITH_NET_SIMULATION
// 시뮬레이터는 받은 것을 붙잡았다가 다른 자리에 채운다.
TEST(NetReceiveLane_HeldPacketsKeepTheirSlotsApart) {
    SystemAllocator system;
    LaneBed bed(system);
    REQUIRE(bed.Open({.slotCount = 4}));
    NetSimulationConditions conditions;
    conditions.delayMs = 20.0F;
    bed.target->Simulator()->SetConditions(conditions);
    REQUIRE(bed.lane.TryStart(*bed.target));
    bed.lane.Pause();
    for (uint32 round = 0; round < 100; ++round) {
        REQUIRE(bed.Send(3));
        bed.Read();
        (void)bed.Take();
        bed.network.Advance(5'000'000);
    }

    for (uint32 round = 0; round < 100; ++round) {
        bed.network.Advance(5'000'000);
        bed.Read();
        (void)bed.Take();
    }

    CHECK((bed.taken == 300 && bed.lane.MissingSlotCount() == 0));
}
#endif

TEST(NetReceiveLane_ErrorsComeAfterWhatWasRead) {
    for (const bool isThreaded : {true, false}) {
        SystemAllocator system;
        LaneBed bed(system);
        REQUIRE(bed.Open({.slotCount = 64, .isThreaded = isThreaded}));
        REQUIRE(bed.lane.TryStart(*bed.target));
        // 읽으려 하거나 기다리는 동안 망가진다.
        REQUIRE(bed.network.BreakSocket(bed.target->LocalAddress()));
        REQUIRE(WaitUntil([&]() noexcept {
            bed.lane.Step();
            return bed.lane.Error() != ErrorCode::None;
        }));
        CHECK((bed.lane.Error() == ErrorCode::IoError && bed.lane.IsRunning()));

        // 끝난 작업을 멈추고 돌려도 오류는 다시 열 때까지 남는다.
        bed.Read();
        REQUIRE(bed.lane.Resume());
        CHECK(bed.lane.Error() == ErrorCode::IoError);
        bed.lane.Pause();
        REQUIRE(bed.target->TryRebind());
        bed.lane.ForgetError();
        REQUIRE(bed.Send(5));
        bed.Read();
        CHECK(bed.lane.Error() == ErrorCode::None);

        // 줄에 다섯이 있는 채로 망가진다.
        REQUIRE(bed.network.BreakSocket(bed.target->LocalAddress()));
        bed.Read();
        CHECK(bed.lane.Error() == ErrorCode::IoError);
        CHECK(bed.Take() == 5);
        CHECK(bed.lane.MissingSlotCount() == 0);
        // 오류로 끝난 채, 돌리라고 한 채 없앤다.
        REQUIRE(bed.lane.Resume());
    }
}

TEST(NetReceiveLane_StartsOnlyWhenEverythingIsThere) {
    REQUIRE(TryRegisterNetTransportStats());
    SystemAllocator system;
    rocks::test::NFailAllocator failing(system);
    bool finished = false;
    for (uint64 attempt = 1; attempt < 64 && !finished; ++attempt) {
        LaneBed bed(failing);
        failing.FailOnAttempt(attempt);
        const bool isOpen = bed.Open({.slotCount = 16});
        const bool isStarted = isOpen && bed.lane.TryStart(*bed.target).IsOk();
        finished = failing.Attempts() < attempt;
        failing.DisableFailure();
        CHECK(finished == isStarted);
        CHECK(isStarted == bed.lane.IsRunning());
    }

    CHECK(finished);

    // 스레드를 만들지 못한다.
    LaneBed bed(system);
    const auto refuse = [](void*, platform::Thread&, platform::Thread::Entry, void*,
                           const platform::ThreadOptions& options) noexcept {
        CHECK(options.priority == platform::ThreadPriority::AboveNormal);
        return platform::ThreadStatus::SystemError;
    };
    REQUIRE(bed.Open({.slotCount = 16, .launch = refuse}));
    CHECK(bed.lane.TryStart(*bed.target).Error() == ErrorCode::OutOfMemory);
    CHECK(!bed.lane.IsRunning());

    NetReceiveLane bad(system);
    CHECK(bad.TryInitialize({.slotCount = 0}).Error() == ErrorCode::InvalidArgument);
    CHECK(bad.TryInitialize({.slotCount = NetReceiveLaneMaxSlots + 1}).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(bad.TryStart(*bed.target).Error() == ErrorCode::InvalidArgument);
    REQUIRE(bad.TryInitialize({.slotCount = 1}));
    CHECK(bad.TryInitialize({.slotCount = 1}).Error() == ErrorCode::AlreadyExists);
    CHECK(bad.SlotCount() == 2);
}

TEST(NetReceiveLane_AFailedResumeIsAnError) {
    SystemAllocator system;
    rocks::test::NFailAllocator failing(system);
    LaneBed bed(failing);
    REQUIRE(bed.Open({.slotCount = 16}));
    REQUIRE(bed.lane.TryStart(*bed.target));
    bed.lane.Pause();
    REQUIRE(bed.Send(3));
    failing.FailFromAttempt(1);
    CHECK(bed.lane.Resume().Error() == ErrorCode::OutOfMemory);
    failing.DisableFailure();
    CHECK(bed.lane.Error() == ErrorCode::OutOfMemory);
    // 오류가 남아 있으면 돌리라고 해도 읽지 않는다.
    bed.lane.Pause();
    bed.Read();
    CHECK((bed.Take() == 0 && bed.lane.Error() == ErrorCode::OutOfMemory));
    bed.lane.ForgetError();
    bed.Read();
    CHECK(bed.Take() == 3);
}

// 기다리던 lane이 오류를 알리고, 다시 열면 이어진다. 첫 오류가 읽기에서 날지 대기에서 날지는
// 정해지지 않으므로 되풀이한다.
TEST(NetReceiveLane_WaitingLanesNoticeABrokenSocket) {
    SystemAllocator system;
    LaneBed bed(system);
    REQUIRE(bed.Open({.slotCount = 16}));
    REQUIRE(bed.lane.TryStart(*bed.target));
    for (uint32 round = 0; round < 50; ++round) {
        REQUIRE(bed.Send(1));
        REQUIRE(bed.TakeAll());
        for (uint32 turn = 0; turn < round * 20; ++turn) {
            platform::YieldThread();
        }

        REQUIRE(bed.network.BreakSocket(bed.target->LocalAddress()));
        REQUIRE(WaitUntil([&]() noexcept { return bed.lane.Error() == ErrorCode::IoError; }));
        bed.lane.Pause();
        REQUIRE(bed.target->TryRebind());
        bed.lane.ForgetError();
        REQUIRE(bed.lane.Resume());
    }
}

// lane이 읽는 소켓으로 다른 스레드가 보낸다. 서버의 보통 상태다.
TEST(NetReceiveLane_ReadsWhileTheSameSocketSends) {
    for (const bool isOsSocket : {false, true}) {
        SystemAllocator system;
        LaneBed bed(system);
        REQUIRE(bed.Open({.slotCount = 32}, isOsSocket));
        REQUIRE(bed.lane.TryStart(*bed.target));
        uint8 bytes[16];
        uint32 answered = 0;
        for (uint32 round = 0; round < 300; ++round) {
            for (uint32 index = 0; index < 10; ++index) {
                REQUIRE(bed.Send(1));
                REQUIRE(SendNumber(*bed.target, bed.sender->LocalAddress(), index, bed.stats));
            }

            // 상대에게 온 것도 세어 소켓의 버퍼가 넘치지 않게 한다.
            REQUIRE(WaitUntil([&]() noexcept {
                NetReceiveSlot slot;
                slot.buffer = Span<uint8>(bytes);
                auto received = bed.sender->TryReceive(Span<NetReceiveSlot>(&slot, 1), bed.stats);
                answered += received ? received.Value().count : 0;
                return answered == (round + 1) * 10;
            }));
            REQUIRE(bed.TakeAll());
        }

        bed.lane.Pause();
        CHECK(bed.lane.MissingSlotCount() == 0);
    }
}

#if ROCKS_WITH_NET_SIMULATION
// 시뮬레이터가 붙잡은 송신은 보낸 쪽이 다시 부르지 않아도 lane이 때가 되면 내보낸다.
TEST(NetReceiveLane_ReleasesWhatTheSimulatorHolds) {
    SystemAllocator system;
    LaneBed bed(system);
    REQUIRE(bed.Open({.slotCount = 32}, true));
    bed.target->Simulator()->SetConditions({.delayMs = 3.0F});
    REQUIRE(bed.lane.TryStart(*bed.target));
    uint8 bytes[16];
    for (uint32 round = 0; round < 20; ++round) {
        REQUIRE(bed.Send(5));
        for (uint32 number = 0; number < 5; ++number) {
            REQUIRE(SendNumber(*bed.target, bed.sender->LocalAddress(), number, bed.stats));
        }

        uint32 answered = 0;
        REQUIRE(WaitUntil([&]() noexcept {
            NetReceiveSlot slot;
            slot.buffer = Span<uint8>(bytes);
            auto received = bed.sender->TryReceive(Span<NetReceiveSlot>(&slot, 1), bed.stats);
            answered += received ? received.Value().count : 0;
            return answered == 5;
        }));
        REQUIRE(bed.TakeAll());
    }
}
#endif

// 자리보다 긴 datagram은 버린다. 버린 자리를 메우느라 buffer가 자리를 바꿔도 번호가 섞이지 않는다.
TEST(NetReceiveLane_SkipsDatagramsThatAreTooLong) {
    SystemAllocator system;
    LaneBed bed(system);
    REQUIRE(bed.Open({.slotCount = 32}, true));
    REQUIRE(bed.lane.TryStart(*bed.target));
    static constexpr uint8 Long[NetMaxDatagramBytes + 100] = {};
    for (uint32 round = 0; round < 40; ++round) {
        for (uint32 index = 0; index < 6; ++index) {
            const NetSendDatagram datagram{bed.target->LocalAddress(), Span<const uint8>(Long)};
            REQUIRE(bed.sender->TrySend(Span<const NetSendDatagram>(&datagram, 1), bed.stats));
            REQUIRE(bed.Send(1));
        }

        REQUIRE(bed.TakeAll());
    }

    bed.lane.Pause();
    CHECK(bed.lane.MissingSlotCount() == 0);
    CHECK(bed.lane.Stats().Total(StatSocketRecvTruncated) == 40 * 6);
}

// 새 소켓에서도 lane이 깬다. OS 소켓은 읽기를 알리는 event까지 새것이다.
TEST(NetReceiveLane_ReadsAReopenedOsSocket) {
    SystemAllocator system;
    LaneBed bed(system);
    REQUIRE(bed.Open({.slotCount = 32}, true));
    REQUIRE(bed.lane.TryStart(*bed.target));
    for (uint32 round = 0; round < 30; ++round) {
        bed.lane.Pause();
        REQUIRE(bed.target->TryRebind());
        REQUIRE(bed.lane.Resume());
        REQUIRE(bed.Send(3));
        REQUIRE(bed.TakeAll());
    }
}

namespace {

struct SenderThread {
    static void Run(void* raw) noexcept {
        auto& self = *static_cast<SenderThread*>(raw);
        for (uint32 number = 0; number < self.count; ++number) {
            // OS가 버퍼에 다 담지 못해 버리지 않도록, 받은 것보다 너무 앞서지 않는다.
            while (number >= self.handled.Load<platform::MemoryOrder::Relaxed>() + MostAhead) {
                platform::YieldThread();
            }

            if (!SendNumber(*self.socket, self.to, number, self.stats)) {
                ++self.failed;
            }
        }
    }

    static constexpr uint32 MostAhead = 64;
    UniquePtr<NetSocket> socket;
    NetAddress to;
    platform::Atomic<uint32> handled{0};
    uint32 count = 0;
    uint32 failed = 0;
    NetStatBlock stats;
    platform::Thread thread;
};

} // namespace

// 자리가 둘뿐이라 lane이 거의 datagram마다 자리를 기다린다. 자리가 돌아온 것을 한 번이라도 놓치면
// 끝나지 않는다.
TEST(NetReceiveLane_NeverMissesAReturnedSlot) {
    SystemAllocator system;
    LaneBed bed(system);
    REQUIRE(bed.Open({.slotCount = 2}));
    SenderThread sender;
    sender.socket = Move(bed.sender);
    sender.to = bed.target->LocalAddress();
    sender.count = 200'000;
    REQUIRE(bed.lane.TryStart(*bed.target));
    REQUIRE(sender.thread.Start(&SenderThread::Run, &sender) == platform::ThreadStatus::Success);
    // 코어가 모자라면 자리 하나에 문맥 전환 하나가 들어 아주 느리다. 전체 시간이 아니라
    // 나아가는지를 본다.
    uint32 total = 0;
    bool hasMoved = true;
    while (hasMoved && total != sender.count) {
        hasMoved = WaitUntil([&]() noexcept {
            const uint32 count = bed.lane.Drain(2, [](const NetReceiveSlot&) noexcept {});
            total += count;
            sender.handled.Store<platform::MemoryOrder::Relaxed>(total);
            return count != 0;
        });
    }

    sender.handled.Store<platform::MemoryOrder::Relaxed>(sender.count);
    CHECK((sender.thread.Join() == platform::ThreadStatus::Success && sender.failed == 0));
    CHECK(total == sender.count);
}

// 여러 스레드가 쉬지 않고 보내는 동안 거듭 멈추고 돌린다. 소켓은 OS의 것이다.
TEST(NetReceiveLane_ReadsAnOsSocketWhileOthersSend) {
    constexpr uint32 SenderCount = 3;
    constexpr uint32 DatagramCount = 2'000;
    SystemAllocator system;
    LaneBed bed(system);
    REQUIRE(bed.Open({.slotCount = 128}, true));
    SenderThread senders[SenderCount];
    for (SenderThread& sender : senders) {
        NetSocketDesc desc;
        desc.bindAddress = NetAddress::Ipv4Loopback(0);
        auto opened = NetSocket::TryOpen(desc);
        REQUIRE(opened);
        auto kept = UniquePtr<NetSocket>::TryMake(system, Move(opened.Value()));
        REQUIRE(kept);
        sender.socket = Move(kept.Value());
        sender.to = bed.target->LocalAddress();
        sender.count = DatagramCount;
    }

    REQUIRE(bed.lane.TryStart(*bed.target));
    for (SenderThread& sender : senders) {
        REQUIRE(sender.thread.Start(&SenderThread::Run, &sender) ==
                platform::ThreadStatus::Success);
    }

    uint32 next[SenderCount] = {};
    uint32 total = 0;
    uint32 round = 0;
    const bool hasAll = WaitUntil([&]() noexcept {
        if (++round % 8 == 0) {
            bed.lane.Pause();
            CHECK(bed.lane.Resume());
        }

        total += bed.lane.Drain(100, [&](const NetReceiveSlot& slot) noexcept {
            uint32 number = 0;
            platform::MemoryCopy(&number, slot.buffer.Data(), sizeof(number));
            for (uint32 index = 0; index < SenderCount; ++index) {
                if (slot.address == senders[index].socket->LocalAddress()) {
                    CHECK(number == next[index]);
                    ++next[index];
                    senders[index].handled.Store<platform::MemoryOrder::Relaxed>(next[index]);
                }
            }
        });
        return total == SenderCount * DatagramCount;
    });
    for (SenderThread& sender : senders) {
        CHECK(sender.thread.Join() == platform::ThreadStatus::Success);
        CHECK(sender.failed == 0);
    }

    CHECK(hasAll);
    CHECK((next[0] == DatagramCount && next[1] == DatagramCount && next[2] == DatagramCount));
    bed.lane.Stop();
    CHECK(bed.lane.MissingSlotCount() == 0);
}

} // namespace net_receive_lane_tests_file
} // namespace rocks::net::test
