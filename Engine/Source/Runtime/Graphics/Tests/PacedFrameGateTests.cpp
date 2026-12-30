#include <Graphics/PacedFrameGate.h>
#include <Platform/Fatal.h>
#include <Platform/Thread.h>
#include <TestSupport/Test.h>

using namespace rocks;
namespace paced_frame_gate_tests_file {

using namespace rocks::graphics;

namespace {

// 무한히 기다리는 게임 lane이다. 시작을 알린 뒤 기다린다.
struct WaitingGame {
    PacedFrameGate* gate = nullptr;
    platform::ManualResetEvent started;
    bool passed = false;

    static void Run(void* raw) noexcept {
        auto* self = static_cast<WaitingGame*>(raw);
        self->started.Signal();
        self->passed = self->gate->Wait(platform::InfiniteTimeout);
    }
};

} // namespace

TEST(PacedFrameGate_LetsOneFrameStayAhead) {
    PacedFrameGate gate;
    CHECK(gate.Wait(0));
    PacedFrameTicket first = gate.Begin();
    CHECK(gate.Outstanding() == 1);
    CHECK(gate.Wait(0));
    PacedFrameTicket second = gate.Begin();
    CHECK(gate.Outstanding() == 2);
    CHECK(!gate.Wait(0));
    CHECK(!gate.Wait(1));

    // 표시 스레드가 첫 프레임을 내보냈다.
    PacedFrameGate* presenter = first.Detach();
    REQUIRE(presenter == &gate);
    CHECK(!first.IsValid());
    CHECK(gate.Outstanding() == 2);
    presenter->Return();
    CHECK(gate.Outstanding() == 1);
    CHECK(gate.Wait(0));
}

// 그리지 못하고 버린 프레임의 표도 돌아온다.
TEST(PacedFrameGate_DroppedTicketsComeBack) {
    PacedFrameGate gate;
    {
        PacedFrameTicket dropped = gate.Begin();
        PacedFrameTicket moved(Move(dropped));
        CHECK(!dropped.IsValid());
        CHECK(moved.IsValid());
        CHECK(moved.Gate() == &gate);
        CHECK(gate.Outstanding() == 1);
    }

    CHECK(gate.Outstanding() == 0);
    PacedFrameTicket kept = gate.Begin();
    PacedFrameTicket replaced = gate.Begin();
    CHECK(gate.Outstanding() == 2);
    // 옮겨 받는 쪽이 갖고 있던 표를 돌려준다.
    kept = Move(replaced);
    CHECK(gate.Outstanding() == 1);
    kept = PacedFrameTicket();
    CHECK(gate.Outstanding() == 0);
    CHECK(PacedFrameTicket().Detach() == nullptr);
}

TEST(PacedFrameGate_ReturningATicketWakesTheGame) {
    PacedFrameGate gate;
    PacedFrameTicket first = gate.Begin();
    PacedFrameTicket second = gate.Begin();
    WaitingGame game;
    game.gate = &gate;
    platform::Thread thread;
    REQUIRE(thread.Start(&WaitingGame::Run, &game) == platform::ThreadStatus::Success);
    (void)game.started.Wait();
    first = PacedFrameTicket();
    if (thread.Join() != platform::ThreadStatus::Success) {
        platform::Fatal("PacedFrameGate test thread failed to join");
    }

    CHECK(game.passed);
    CHECK(gate.Outstanding() == 1);
}

} // namespace paced_frame_gate_tests_file
