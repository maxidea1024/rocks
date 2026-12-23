#include "SaveGameTestSupport.h"

#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Object/NativeClass.h>
#include <Platform/Sync.h>
#include <SaveGame/Private/SaveRequest.h>
#include <SaveGame/Private/SaveRequestQueue.h>
#include <SaveGameTestFixtures/HeroSave.generated.h>
#include <SaveGameTestFixtures/SaveGameTestFixtures.module.generated.h>
#include <TestSupport/NFailAllocator.h>

using namespace rocks;
namespace save_request_queue_tests_file {

using namespace rocks::savegametest;

// 저장 요청 줄의 시험이다(Docs/Design/SaveGame.ko.md SV-D5·SV-D7·SV-D13). IO 스레드의 진행은
// 저장소의 gate로 정하므로 시간에 기대지 않는다.

constexpr Guid QueueRegistrySeed{0x53415645, 2};

// 부른 순서를 글자로 남기는 저장소다. Write·Read는 슬롯의 첫 글자 앞에 W·R을 붙인다.
class RecordingStore final : public SaveSlotStore {
public:
    Result<SaveWriteOutcome> Write(const SaveSlotKey& slot, const SaveDescription&,
                                   Span<const uint8> content) noexcept override {
        Note('W', slot.Name().Data()[0]);
        if (hold) {
            entered.Signal();
            (void)gate.Wait();
        }

        lastWriteBytes = content.Size();
        return failWrites ? Result<SaveWriteOutcome>::Failure(ErrorCode::PermissionDenied)
                          : Result<SaveWriteOutcome>::Success({});
    }

    Result<SaveReadOutcome> Read(const SaveSlotKey& slot, Array<uint8>& content) noexcept override {
        Note('R', slot.Name().Data()[0]);
        (void)content.TryPushBack(uint8{1});
        return Result<SaveReadOutcome>::Failure(ErrorCode::NotFound);
    }

    Result<bool> Exists(const SaveSlotKey& slot) noexcept override {
        Note('E', slot.Name().Data()[0]);
        return Result<bool>::Success(true);
    }

    Result<bool> Delete(const SaveSlotKey& slot) noexcept override {
        Note('D', slot.Name().Data()[0]);
        return Result<bool>::Success(false);
    }

    Result<void> List(uint32, Array<SaveSlotInfo>& slots) noexcept override {
        Note('L', '-');
        slots.Clear();
        return Result<void>::Success();
    }

    // IO 스레드가 쉬는 동안(Flush·Close 뒤)만 읽는다.
    StringView Log() const noexcept {
        return StringView(log, length);
    }

    // 참이면 Write가 entered를 알리고 gate를 기다린다.
    bool hold = false;
    bool failWrites = false;
    usize lastWriteBytes = 0;
    platform::ManualResetEvent entered;
    platform::ManualResetEvent gate;

private:
    void Note(char kind, char slot) noexcept {
        if (length + 2 <= sizeof(log)) {
            log[length++] = kind;
            log[length++] = slot;
        }
    }

    char log[64]{};
    usize length = 0;
};

// 콜백이 받은 것이다.
struct Received {
    uint32 calls = 0;
    ErrorCode error = ErrorCode::None;
    // 여러 콜백이 함께 쓰는 순서 번호다.
    uint32* sequence = nullptr;
    uint32 order = 0;

    template <class T>
    void Take(const Result<T>& result) noexcept {
        ++calls;
        error = result ? ErrorCode::None : result.Error();
        if (sequence != nullptr) {
            order = ++*sequence;
        }
    }
};

template <class Callback, class T>
Callback MakeCallback(Allocator& allocator, Received& received) noexcept {
    auto made = Callback::TryCreate(
        allocator, [&received](Result<T>&& result) noexcept { received.Take(result); });
    return made ? Move(made.Value()) : Callback();
}

struct QueueScene {
    explicit QueueScene(Allocator& allocator) noexcept
        : allocator(allocator), types(allocator), objects(allocator, types, QueueRegistrySeed),
          other(allocator, types, Guid{QueueRegistrySeed.high, 3}), queue(allocator, store) {
    }

    ~QueueScene() {
        store.gate.Signal();
        CHECK(queue.Close());
    }

    SharedPtr<SaveRequest> Write(StringView slot, Received* received) noexcept {
        Array<uint8> content(allocator);
        (void)content.TryPushBack(uint8{1});
        SaveWrittenCallback callback;
        if (received != nullptr) {
            callback = MakeCallback<SaveWrittenCallback, SaveWriteOutcome>(allocator, *received);
        }

        auto made = SharedPtr<SaveWriteRequest>::TryMake(
            allocator, MakeKey(slot), MakeDescription(), Move(content), Move(callback));
        return made ? SharedPtr<SaveRequest>(Move(made.Value())) : SharedPtr<SaveRequest>();
    }

    SharedPtr<SaveRequest> Read(StringView slot, Received& received,
                                ObjectRegistry* registry = nullptr) noexcept {
        auto made = SharedPtr<SaveReadRequest>::TryMake(
            allocator, allocator, registry != nullptr ? *registry : objects, MakeKey(slot),
            SaveDataLoadOptions{},
            MakeCallback<SaveLoadedCallback, LoadedSave>(allocator, received));
        return made ? SharedPtr<SaveRequest>(Move(made.Value())) : SharedPtr<SaveRequest>();
    }

    SharedPtr<SaveRequest> Exists(StringView slot, Received& received) noexcept {
        auto made = SharedPtr<SaveExistsRequest>::TryMake(
            allocator, MakeKey(slot), MakeCallback<SaveFoundCallback, bool>(allocator, received));
        return made ? SharedPtr<SaveRequest>(Move(made.Value())) : SharedPtr<SaveRequest>();
    }

    // IO 스레드를 첫 저장 안에 세운다. gate를 켤 때까지 뒤의 요청은 시작하지 않는다.
    bool HoldLane() noexcept {
        store.hold = true;
        if (!queue.Submit(Write("hold", nullptr))) {
            return false;
        }

        return store.entered.Wait() == platform::WaitResult::Signaled;
    }

    // gate를 켜고 받은 일이 모두 끝날 때까지 기다린다.
    bool ReleaseLane() noexcept {
        store.gate.Signal();
        return static_cast<bool>(queue.Flush());
    }

    Allocator& allocator;
    TypeRegistry types;
    ObjectRegistry objects;
    ObjectRegistry other;
    RecordingStore store;
    SaveRequestQueue queue;
};

// 저장소 일은 받은 순서대로 하고, 결과는 DeliverFinished가 받은 순서대로 한 번씩 전한다.
TEST(SaveGame_QueueKeepsOrderAndDeliversOnCall) {
    SystemAllocator allocator;
    QueueScene scene(allocator);
    REQUIRE(scene.queue.Start());
    REQUIRE(scene.HoldLane());
    uint32 sequence = 0;
    Received written{.sequence = &sequence};
    Received read{.sequence = &sequence};
    Received exists{.sequence = &sequence};
    const SharedPtr<SaveRequest> first = scene.Write("a", &written);
    REQUIRE(scene.queue.Submit(first));
    REQUIRE(scene.queue.Submit(scene.Read("a", read)));
    REQUIRE(scene.queue.Submit(scene.Exists("a", exists)));
    CHECK(!first->IsFinished());
    scene.queue.DeliverFinished();
    CHECK(written.calls + read.calls + exists.calls == 0);

    REQUIRE(scene.ReleaseLane());
    CHECK(scene.store.Log() == "WhWaRaEa");
    // 일은 끝났지만 결과는 게임 스레드가 부를 때만 온다.
    CHECK(written.calls + read.calls + exists.calls == 0);
    CHECK(first->IsFinished());
    CHECK(!first->IsDelivered());

    scene.queue.DeliverFinished();
    CHECK(first->IsDelivered());
    CHECK(written.calls == 1 && written.error == ErrorCode::None && written.order == 1);
    CHECK(read.calls == 1 && read.error == ErrorCode::NotFound && read.order == 2);
    CHECK(exists.calls == 1 && exists.error == ErrorCode::None && exists.order == 3);
    CHECK(scene.queue.PendingCount() == 0);
    scene.queue.DeliverFinished();
    CHECK(sequence == 3);
}

// 끝난 앞부분만 전하고 진행 중인 요청 뒤의 것은 기다린다.
TEST(SaveGame_QueueDeliversFinishedPrefix) {
    SystemAllocator allocator;
    QueueScene scene(allocator);
    REQUIRE(scene.queue.Start());
    Received early;
    REQUIRE(scene.queue.Submit(scene.Exists("a", early)));
    REQUIRE(scene.queue.Flush());
    REQUIRE(scene.HoldLane());
    Received late;
    REQUIRE(scene.queue.Submit(scene.Exists("b", late)));
    scene.queue.DeliverFinished();
    CHECK(early.calls == 1);
    CHECK(late.calls == 0);
    CHECK(scene.queue.PendingCount() == 2);
    REQUIRE(scene.ReleaseLane());
    scene.queue.DeliverFinished();
    CHECK(late.calls == 1);
}

// 티켓을 놓으면 콜백은 오지 않는다. 시작하지 않은 읽기는 건너뛰고 저장은 끝까지 한다.
TEST(SaveGame_DroppedTicketSkipsReadsAndKeepsWrites) {
    SystemAllocator allocator;
    QueueScene scene(allocator);
    REQUIRE(scene.queue.Start());
    REQUIRE(scene.HoldLane());
    Received written;
    Received read;
    {
        SharedPtr<SaveRequest> write = scene.Write("a", &written);
        SharedPtr<SaveRequest> load = scene.Read("b", read);
        REQUIRE(scene.queue.Submit(write));
        REQUIRE(scene.queue.Submit(load));
        SaveTicket writeTicket(Move(write));
        SaveTicket loadTicket(Move(load));
        CHECK(writeTicket.IsValid());
        CHECK(!writeTicket.IsDone());
        // 옮긴 티켓은 비고, 관심은 새 티켓이 가진다.
        SaveTicket moved(Move(writeTicket));
        CHECK(!writeTicket.IsValid());
        CHECK(moved.IsValid());
    }

    REQUIRE(scene.ReleaseLane());
    scene.queue.DeliverFinished();
    CHECK(scene.store.Log() == "WhWa");
    CHECK(written.calls == 0);
    CHECK(read.calls == 0);
    CHECK(scene.queue.PendingCount() == 0);
}

// 콜백 안에서 자기 티켓을 놓아도 되고, 끝난 티켓은 줄보다 오래 살아도 된다.
TEST(SaveGame_TicketResetInsideCallbackAndAfterQueue) {
    SystemAllocator allocator;
    SaveTicket survivor;
    SaveTicket inside;
    bool doneInside = false;
    {
        QueueScene scene(allocator);
        REQUIRE(scene.queue.Start());
        auto callback = SaveFoundCallback::TryCreate(
            allocator, [&inside, &doneInside](Result<bool>&&) noexcept {
                doneInside = inside.IsDone();
                inside.Reset();
            });
        REQUIRE(callback);
        auto made =
            SharedPtr<SaveExistsRequest>::TryMake(allocator, MakeKey("a"), Move(callback.Value()));
        REQUIRE(made);
        SharedPtr<SaveRequest> request = Move(made.Value());
        REQUIRE(scene.queue.Submit(request));
        inside = SaveTicket(Move(request));
        Received later;
        SharedPtr<SaveRequest> second = scene.Exists("b", later);
        REQUIRE(scene.queue.Submit(second));
        survivor = SaveTicket(Move(second));
        REQUIRE(scene.queue.Flush());
        scene.queue.DeliverFinished();
        CHECK(doneInside);
        CHECK(!inside.IsValid());
        CHECK(later.calls == 1);
        CHECK(survivor.IsDone());
    }

    CHECK(survivor.IsValid());
    survivor.Reset();
    CHECK(!survivor.IsValid());
    CHECK(!survivor.IsDone());
}

// 콜백이 세운 요청은 그 자리에서 끝나도 다음 DeliverFinished가 전한다.
TEST(SaveGame_CallbackSubmitsNextRequest) {
    SystemAllocator allocator;
    QueueScene scene(allocator);
    REQUIRE(scene.queue.Start());
    Received next;
    bool submitted = false;
    auto callback = SaveFoundCallback::TryCreate(
        allocator, [&scene, &next, &submitted](Result<bool>&&) noexcept {
            submitted = static_cast<bool>(scene.queue.Submit(scene.Exists("b", next))) &&
                        static_cast<bool>(scene.queue.Flush());
            // 전하는 도중에 다시 불러도 아무 일도 하지 않는다.
            scene.queue.DeliverFinished();
        });
    REQUIRE(callback);
    auto made =
        SharedPtr<SaveExistsRequest>::TryMake(allocator, MakeKey("a"), Move(callback.Value()));
    REQUIRE(made);
    REQUIRE(scene.queue.Submit(Move(made.Value())));
    REQUIRE(scene.queue.Flush());
    scene.queue.DeliverFinished();
    CHECK(submitted);
    CHECK(next.calls == 0);
    CHECK(scene.queue.PendingCount() == 1);
    scene.queue.DeliverFinished();
    CHECK(next.calls == 1);
}

// World가 끝나면 그 Registry에 만들 읽기만 바로 Cancelled를 한 번 받는다.
TEST(SaveGame_RegistryEndCancelsItsLoads) {
    SystemAllocator allocator;
    QueueScene scene(allocator);
    REQUIRE(scene.queue.Start());
    REQUIRE(scene.HoldLane());
    Received ended;
    Received kept;
    Received written;
    REQUIRE(scene.queue.Submit(scene.Read("a", ended)));
    REQUIRE(scene.queue.Submit(scene.Read("b", kept, &scene.other)));
    REQUIRE(scene.queue.Submit(scene.Write("c", &written)));
    scene.queue.CancelLoadsInto(scene.objects);
    CHECK(ended.calls == 1);
    CHECK(ended.error == ErrorCode::Cancelled);
    CHECK(kept.calls == 0);
    CHECK(written.calls == 0);
    scene.queue.CancelLoadsInto(scene.objects);
    REQUIRE(scene.ReleaseLane());
    scene.queue.DeliverFinished();
    CHECK(scene.store.Log() == "WhRbWc");
    CHECK(ended.calls == 1);
    CHECK(kept.calls == 1 && kept.error == ErrorCode::NotFound);
    CHECK(written.calls == 1 && written.error == ErrorCode::None);
}

// 이미 읽었지만 전하지 않은 읽기도 World가 끝나면 Cancelled를 한 번 받는다.
TEST(SaveGame_RegistryEndCancelsFinishedLoads) {
    SystemAllocator allocator;
    QueueScene scene(allocator);
    REQUIRE(scene.queue.Start());
    Received ended;
    REQUIRE(scene.queue.Submit(scene.Read("a", ended)));
    REQUIRE(scene.queue.Flush());
    CHECK(scene.store.Log() == "Ra");
    scene.queue.CancelLoadsInto(scene.objects);
    CHECK(ended.calls == 1 && ended.error == ErrorCode::Cancelled);
    scene.queue.DeliverFinished();
    CHECK(ended.calls == 1);
    CHECK(scene.queue.PendingCount() == 0);
}

// Registry의 정리가 시작된 뒤에 전할 읽기는 객체를 만들지 않고 Cancelled다.
TEST(SaveGame_LoadIntoClosedRegistryIsCancelled) {
    SystemAllocator allocator;
    QueueScene scene(allocator);
    REQUIRE(scene.queue.Start());
    Received closed;
    REQUIRE(scene.queue.Submit(scene.Read("a", closed)));
    REQUIRE(scene.queue.Flush());
    CHECK(!scene.objects.IsClosed());
    REQUIRE(scene.objects.Shutdown(scene.objects.OwnerAccess()));
    CHECK(scene.objects.IsClosed());
    scene.queue.DeliverFinished();
    CHECK(closed.calls == 1 && closed.error == ErrorCode::Cancelled);
}

// 읽은 뒤 전하기 전에 티켓을 놓아도 콜백은 오지 않는다.
TEST(SaveGame_DroppedTicketAfterFinishStaysSilent) {
    SystemAllocator allocator;
    QueueScene scene(allocator);
    REQUIRE(scene.queue.Start());
    Received read;
    SharedPtr<SaveRequest> request = scene.Read("a", read);
    REQUIRE(scene.queue.Submit(request));
    SaveTicket ticket(Move(request));
    REQUIRE(scene.queue.Flush());
    ticket.Reset();
    scene.queue.DeliverFinished();
    CHECK(read.calls == 0);
    CHECK(scene.queue.PendingCount() == 0);
}

// 결과를 전한 요청은 티켓이 살아 있어도 저장 내용의 메모리를 쥐지 않는다.
TEST(SaveGame_FinishedRequestReleasesContent) {
    SystemAllocator allocator;
    SystemAllocator contents;
    QueueScene scene(allocator);
    REQUIRE(scene.queue.Start());
    Array<uint8> bytes(contents);
    REQUIRE(bytes.TryPushBack(uint8{1}));
    Received written;
    auto write = SharedPtr<SaveWriteRequest>::TryMake(
        allocator, MakeKey("a"), MakeDescription(), Move(bytes),
        MakeCallback<SaveWrittenCallback, SaveWriteOutcome>(allocator, written));
    Received loaded;
    auto read = SharedPtr<SaveReadRequest>::TryMake(
        allocator, contents, scene.objects, MakeKey("a"), SaveDataLoadOptions{},
        MakeCallback<SaveLoadedCallback, LoadedSave>(allocator, loaded));
    REQUIRE(write && read);
    const SharedPtr<SaveRequest> heldWrite = write.Value();
    const SharedPtr<SaveRequest> heldRead = read.Value();
    REQUIRE(scene.queue.Submit(heldWrite));
    REQUIRE(scene.queue.Submit(heldRead));
    REQUIRE(scene.queue.Flush());
    CHECK(contents.Stats().liveAllocations == 2);
    scene.queue.DeliverFinished();
    CHECK(written.calls == 1);
    CHECK(loaded.calls == 1);
    CHECK(contents.Stats().liveAllocations == 0);
}

// 줄이 닫힐 때 MustComplete를 물으면 gate를 켠다. 앞선 읽기의 건너뛰기 표시가 모두 선 뒤에 IO
// 스레드가 풀리게 하는 시험 요청이다.
class GateOpeningRequest final : public SaveRequest {
public:
    explicit GateOpeningRequest(platform::ManualResetEvent& gate) noexcept : gate_(gate) {
    }

    bool MustComplete() const noexcept override {
        gate_.Signal();
        return true;
    }

protected:
    void Run(SaveSlotStore&) noexcept override {
    }

    void Publish() noexcept override {
    }

    void PublishError(ErrorCode) noexcept override {
    }

    void ClearCallback() noexcept override {
    }

private:
    platform::ManualResetEvent& gate_;
};

// 종료는 남은 저장과 지우기를 끝까지 하고, 시작하지 않은 읽기를 취소하고, 결과를 모두 전한다.
TEST(SaveGame_CloseFinishesWritesAndCancelsReads) {
    SystemAllocator allocator;
    QueueScene scene(allocator);
    REQUIRE(scene.queue.Start());
    REQUIRE(scene.HoldLane());
    Received written;
    Received read;
    Received deleted;
    REQUIRE(scene.queue.Submit(scene.Write("a", &written)));
    REQUIRE(scene.queue.Submit(scene.Read("b", read)));
    auto remove = SharedPtr<SaveDeleteRequest>::TryMake(
        allocator, MakeKey("c"), MakeCallback<SaveFoundCallback, bool>(allocator, deleted));
    REQUIRE(remove);
    REQUIRE(scene.queue.Submit(Move(remove.Value())));
    auto opener = SharedPtr<GateOpeningRequest>::TryMake(allocator, scene.store.gate);
    REQUIRE(opener);
    REQUIRE(scene.queue.Submit(Move(opener.Value())));

    REQUIRE(scene.queue.Close());
    CHECK(scene.store.Log() == "WhWaDc");
    CHECK(written.calls == 1 && written.error == ErrorCode::None);
    CHECK(read.calls == 1 && read.error == ErrorCode::Cancelled);
    CHECK(deleted.calls == 1 && deleted.error == ErrorCode::None);
    CHECK(scene.queue.PendingCount() == 0);

    // 닫힌 뒤에는 받지 않고 콜백도 부르지 않는다.
    Received refused;
    const auto late = scene.queue.Submit(scene.Write("d", &refused));
    REQUIRE(!late);
    CHECK(late.Error() == ErrorCode::ShuttingDown);
    CHECK(refused.calls == 0);
    REQUIRE(!scene.queue.Flush());
    CHECK(scene.queue.Close());
}

// 닫기 전에 이미 끝난 읽기도 결과가 아니라 Cancelled를 받는다. IO 스레드가 얼마나 빨랐는지에 따라
// 종료 때의 결과가 달라지지 않는다. 저장의 결과는 그대로 전한다.
TEST(SaveGame_CloseCancelsFinishedReads) {
    SystemAllocator allocator;
    QueueScene scene(allocator);
    REQUIRE(scene.queue.Start());
    Received exists;
    Received written;
    REQUIRE(scene.queue.Submit(scene.Exists("a", exists)));
    REQUIRE(scene.queue.Submit(scene.Write("b", &written)));
    REQUIRE(scene.queue.Flush());
    CHECK(scene.store.Log() == "EaWb");
    REQUIRE(scene.queue.Close());
    CHECK(exists.calls == 1 && exists.error == ErrorCode::Cancelled);
    CHECK(written.calls == 1 && written.error == ErrorCode::None);
}

// 저장소의 오류는 콜백이 그대로 받는다.
TEST(SaveGame_QueuePassesStoreErrors) {
    SystemAllocator allocator;
    QueueScene scene(allocator);
    REQUIRE(scene.queue.Start());
    scene.store.failWrites = true;
    Received written;
    REQUIRE(scene.queue.Submit(scene.Write("a", &written)));
    REQUIRE(scene.queue.Submit(scene.Write("b", nullptr)));
    REQUIRE(scene.queue.Flush());
    scene.queue.DeliverFinished();
    CHECK(written.calls == 1);
    CHECK(written.error == ErrorCode::PermissionDenied);
    CHECK(scene.queue.PendingCount() == 0);
}

platform::ThreadStatus RefuseThread(void*, platform::Thread&, platform::Thread::Entry, void*,
                                    const platform::ThreadOptions&) noexcept {
    return platform::ThreadStatus::SystemError;
}

// 스레드를 만들지 못하면 줄은 닫힌 채로 남는다.
TEST(SaveGame_QueueStartFailureLeavesItClosed) {
    SystemAllocator allocator;
    QueueScene scene(allocator);
    Received early;
    REQUIRE(!scene.queue.Submit(scene.Exists("a", early)));
    REQUIRE(!scene.queue.Start(&RefuseThread));
    REQUIRE(!scene.queue.Submit(scene.Exists("a", early)));
    CHECK(early.calls == 0);
    REQUIRE(scene.queue.Start());
    REQUIRE(scene.queue.Submit(scene.Exists("a", early)));
    REQUIRE(scene.queue.Flush());
    scene.queue.DeliverFinished();
    CHECK(early.calls == 1);
}

// 줄에 세우다 할당이 실패하면 요청은 실행되지 않고 줄도 그대로다.
TEST(SaveGame_QueueSubmitSurvivesAllocationFailure) {
    SystemAllocator system;
    rocks::test::NFailAllocator allocator(system);
    SystemAllocator requests;
    bool finished = false;
    uint32 failures = 0;
    for (uint64 attempt = 1; attempt < 32 && !finished; ++attempt) {
        // 줄이 앞에서 늘린 자리를 다시 쓰지 않게 시도마다 새로 만든다.
        RecordingStore store;
        SaveRequestQueue queue(allocator, store);
        REQUIRE(queue.Start());
        Received received;
        auto made = SharedPtr<SaveExistsRequest>::TryMake(
            requests, MakeKey("a"), MakeCallback<SaveFoundCallback, bool>(requests, received));
        REQUIRE(made);
        allocator.FailOnAttempt(attempt);
        const auto submitted = queue.Submit(Move(made.Value()));
        // 일이 끝난 뒤에 되돌린다. IO 스레드는 반환만 하므로 시도 수를 바꾸지 않는다.
        const bool flushed = static_cast<bool>(queue.Flush());
        allocator.DisableFailure();
        CHECK(flushed);
        queue.DeliverFinished();
        CHECK(queue.PendingCount() == 0);
        if (submitted) {
            finished = true;
            CHECK(received.calls == 1);
        } else {
            ++failures;
            CHECK(submitted.Error() == ErrorCode::OutOfMemory);
            CHECK(received.calls == 0);
        }

        CHECK(queue.Close());
    }

    CHECK(finished);
    // 줄의 자리와 IO 스레드의 작업 자리다.
    CHECK(failures >= 2);
}

} // namespace save_request_queue_tests_file
