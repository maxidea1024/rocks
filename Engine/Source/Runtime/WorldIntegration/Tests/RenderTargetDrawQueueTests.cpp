#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <TestSupport/Test.h>
#include <WorldIntegration/Rendering/RenderTargetDrawQueue.h>

// render target 그리기의 줄 시험이다(Docs/Design/RenderTargetTexture 7.4절): 번호 순서, 다시
// 보내기, 취소, 잃은 통지.
namespace rocks::test {

namespace render_target_draw_queue_tests_file {

using Queue = RenderTargetDrawQueue;

struct QueueRig {
    // 새 요청의 번호다(실패면 0).
    uint64 Add() noexcept {
        Queue::Entry entry;
        entry.number = Queue::NextNumber();
        const uint64 number = entry.number;
        return queue.Add(Move(entry)) ? number : 0;
    }

    // 기다리는 요청을 모두 packet 하나로 보내고 그 수를 돌려준다.
    uint32 Send(bool accepted = true) noexcept {
        uint32 sent = 0;
        if (queue.CanSend()) {
            for (Queue::Entry& entry : queue.Entries()) {
                if (entry.state == Queue::State::Waiting) {
                    Queue::Load(entry);
                    ++sent;
                }
            }
        }

        queue.Commit(accepted);
        return sent;
    }

    // 끝난 요청 하나를 꺼내 number인지 본다.
    bool Take(uint64 number) noexcept {
        return queue.TakeFinished(taken) && taken.number == number;
    }

    SystemAllocator allocator;
    Queue queue{allocator};
    Queue::Entry taken;
};

} // namespace render_target_draw_queue_tests_file

using namespace render_target_draw_queue_tests_file;

// 세 packet이 떠 있을 때 첫 요청이 돌아오면, 보낸 것이 모두 돌아올 때까지 새 요청도 보내지 않는다.
// 그 뒤 가장 작은 번호부터 한꺼번에 보낸다.
TEST(WorldIntegration_RenderTargetDrawQueueKeepsOrder) {
    QueueRig rig;
    const uint64 first = rig.Add();
    REQUIRE((first != 0 && rig.Send() == 1));
    const uint64 second = rig.Add();
    REQUIRE((second > first && rig.Send() == 1));
    const uint64 third = rig.Add();
    REQUIRE((third > second && rig.Send() == 1));
    CHECK(rig.queue.OldestLive() == first && rig.queue.LiveCount() == 3);

    CHECK(rig.queue.Deliver(first, ErrorCode::NotReady, false));
    const uint64 fourth = rig.Add();
    CHECK(!rig.queue.CanSend() && rig.Send() == 0);
    CHECK(rig.queue.Deliver(second, ErrorCode::NotReady, false));
    CHECK(!rig.queue.CanSend());
    CHECK(rig.queue.Deliver(third, ErrorCode::NotReady, false));
    REQUIRE(rig.queue.CanSend());
    CHECK(rig.queue.OldestLive() == first);
    uint64 previous = 0;
    for (const Queue::Entry& entry : rig.queue.Entries()) {
        CHECK(entry.number > previous);
        previous = entry.number;
    }

    CHECK(rig.Send() == 4);
    for (const uint64 number : {first, second, third, fourth}) {
        CHECK(rig.queue.Deliver(number, ErrorCode::None, true));
        CHECK(!rig.queue.Deliver(number, ErrorCode::None, true));
    }

    for (const uint64 number : {first, second, third, fourth}) {
        REQUIRE(rig.Take(number));
        CHECK(rig.taken.mayBeWritten && rig.taken.error == ErrorCode::None);
    }

    CHECK(rig.queue.OldestLive() == 0 && rig.queue.LiveCount() == 0);
}

// 거부된 packet의 요청은 다음 packet에 다시 간다. 실패한 요청은 다시 가지 않는다.
TEST(WorldIntegration_RenderTargetDrawQueueCommit) {
    QueueRig rig;
    const uint64 first = rig.Add();
    const uint64 second = rig.Add();
    CHECK(rig.Send(false) == 2);
    // 보내지 않은 요청의 결과는 이 줄의 것이 아니다.
    CHECK(!rig.queue.Deliver(first, ErrorCode::None, true));
    CHECK(rig.Send() == 2);
    CHECK(rig.Send() == 0);
    CHECK(rig.queue.Deliver(first, ErrorCode::DependencyFailed, false));
    REQUIRE(rig.Take(first));
    CHECK(rig.taken.error == ErrorCode::DependencyFailed && !rig.taken.mayBeWritten);
    CHECK(rig.queue.OldestLive() == second);
    CHECK(rig.Send() == 0);
    // 그린 뒤에 실패했다. 오류여도 대상은 바뀌었다.
    CHECK(rig.queue.Deliver(second, ErrorCode::OutOfMemory, true));
    REQUIRE(rig.Take(second));
    CHECK(rig.taken.error == ErrorCode::OutOfMemory && rig.taken.mayBeWritten);
    CHECK(rig.queue.OldestLiveEntry() == nullptr);
}

TEST(WorldIntegration_RenderTargetDrawQueueCancel) {
    QueueRig rig;
    // 보내지 않은 요청은 그 자리에서 끝난다.
    const uint64 unsent = rig.Add();
    CHECK(rig.queue.Cancel(unsent));
    REQUIRE(rig.Take(unsent));
    CHECK(rig.taken.isCancelled && rig.taken.error == ErrorCode::Cancelled);
    CHECK(!rig.taken.mayBeWritten && !rig.queue.Cancel(unsent));

    // 보낸 요청은 결과를 기다린다. 그렸으면 그렇게 적힌다.
    const uint64 drawn = rig.Add();
    const uint64 returned = rig.Add();
    REQUIRE(rig.Send() == 2);
    CHECK(rig.queue.Cancel(drawn) && rig.queue.Cancel(returned));
    CHECK(!rig.queue.TakeFinished(rig.taken) && rig.queue.OldestLive() == drawn);
    CHECK(rig.queue.Deliver(drawn, ErrorCode::None, true));
    REQUIRE(rig.Take(drawn));
    CHECK(rig.taken.isCancelled && rig.taken.mayBeWritten);
    // 돌아온 요청은 다시 보내지 않고 끝나며, 가장 작은 번호가 그 뒤로 옮겨 간다.
    const uint64 later = rig.Add();
    CHECK(rig.queue.Deliver(returned, ErrorCode::NotReady, false));
    REQUIRE(rig.Take(returned));
    CHECK(rig.taken.isCancelled && !rig.taken.mayBeWritten);
    CHECK(rig.queue.OldestLive() == later && rig.Send() == 1);
}

// 통지를 잃은 요청은 그렸을 수 있으므로 다시 보내지 않는다. 기다리던 요청은 그대로 간다.
TEST(WorldIntegration_RenderTargetDrawQueueLosesNotices) {
    QueueRig rig;
    const uint64 returned = rig.Add();
    const uint64 lost = rig.Add();
    REQUIRE(rig.Send() == 2);
    CHECK(rig.queue.Deliver(returned, ErrorCode::NotReady, false));
    CHECK(!rig.queue.CanSend());
    rig.queue.LoseSent();
    REQUIRE(rig.Take(lost));
    CHECK(rig.taken.error == ErrorCode::Destroyed && rig.taken.mayBeWritten);
    // 늦게 온 결과는 받지 않는다.
    CHECK(!rig.queue.Deliver(lost, ErrorCode::None, true));
    CHECK(rig.Send() == 1);
    CHECK(rig.queue.Deliver(returned, ErrorCode::None, true) && rig.Take(returned));
}

TEST(WorldIntegration_RenderTargetDrawQueueCapacity) {
    QueueRig rig;
    for (uint32 index = 0; index < Queue::Capacity; ++index) {
        REQUIRE(rig.Add() != 0);
    }

    Queue::Entry entry;
    entry.number = Queue::NextNumber();
    entry.time = 3.0f;
    CHECK(rig.queue.Add(Move(entry)).Error() == ErrorCode::CapacityExceeded);
    CHECK(entry.time == 3.0f);
    CHECK(rig.Send() == Queue::Capacity);
    rig.queue.FailAll(ErrorCode::Cancelled);
    // 끝난 요청은 세지 않는다.
    CHECK(rig.queue.LiveCount() == 0 && rig.Add() != 0);
    uint32 finished = 0;
    while (rig.queue.TakeFinished(rig.taken)) {
        // 보낸 요청은 그렸을 수 있다.
        CHECK(rig.taken.error == ErrorCode::Cancelled && rig.taken.mayBeWritten);
        ++finished;
    }

    CHECK(finished == Queue::Capacity && rig.queue.LiveCount() == 1);
    rig.queue.FailAll(ErrorCode::Cancelled);
    REQUIRE(rig.queue.TakeFinished(rig.taken));
    CHECK(rig.taken.error == ErrorCode::Cancelled && !rig.taken.mayBeWritten);
}

// 올리기와 읽기는 맨 앞에 왔을 때만 꺼내고, 그 앞까지만 packet에 싣는다.
TEST(WorldIntegration_RenderTargetDrawQueueTransfers) {
    QueueRig rig;
    const auto add = [&](Queue::Kind kind, uint64 group) noexcept {
        Queue::Entry entry;
        entry.number = Queue::NextNumber();
        entry.kind = kind;
        entry.group = group;
        const uint64 number = entry.number;
        CHECK(rig.queue.Add(Move(entry)));
        return number;
    };
    constexpr uint64 Group = 7;
    const uint64 upload = add(Queue::Kind::Upload, Group);
    const uint64 drawn = add(Queue::Kind::Material, Group);
    const uint64 read = add(Queue::Kind::Read, Group);
    const uint64 other = add(Queue::Kind::Clear, 0);
    CHECK(!rig.queue.CanSend());
    Queue::Entry* next = rig.queue.NextTransfer();
    REQUIRE((next != nullptr && next->number == upload));
    Queue::Complete(*next);
    CHECK(rig.queue.NextTransfer() == nullptr && rig.queue.CanSend());
    REQUIRE(rig.Take(upload));
    CHECK((rig.taken.error == ErrorCode::None && !rig.taken.mayBeWritten));
    Queue::Load(rig.queue.Entries()[0]);
    rig.queue.Commit(true);
    CHECK(!rig.queue.CanSend() && rig.queue.NextTransfer() == nullptr);
    // 돌아온 그리기가 다시 그려질 때까지 읽기는 앞에 오지 않는다.
    CHECK(rig.queue.Deliver(drawn, ErrorCode::NotReady, false));
    CHECK(rig.queue.CanSend() && rig.queue.NextTransfer() == nullptr);
    CHECK(rig.queue.CountGroup(Group) == 2);

    // 묶음을 버려도 다른 요청은 남는다. 끝난 것도 꺼낼 때까지 센다.
    rig.queue.DropGroup(Group, false);
    CHECK(rig.queue.CountGroup(Group) == 2);
    REQUIRE(rig.Take(drawn));
    CHECK((rig.taken.error == ErrorCode::Cancelled && !rig.taken.isCancelled));
    REQUIRE(rig.Take(read));
    CHECK((rig.queue.CountGroup(Group) == 0 && rig.queue.OldestLive() == other));
    CHECK(rig.Send() == 1);
}

} // namespace rocks::test
