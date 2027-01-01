#include "../Private/Bulk/BakeBulk.h"
#include "../Private/Extract/ExtractGameLane.h"
#include "IgnisExtractFixture.h"
#include "TestWorker.h"

#include <Core/CancelToken.h>
#include <Platform/Atomics.h>
#include <Platform/Clock.h>
#include <Platform/Thread.h>

// 추출의 창구 시험이다(Docs/Design/Ignis 14.20.10절 IG-V6a): 바로 하기와 맡기기, 예산에 따른
// 나눔, 닫기, 잠깐 연 패키지 닫기, 파일을 옮기기 전의 읽기 멈춤. 예산은 가짜 시계로 잰다.
namespace rocks::ignis_extract_test {

using bake_extract::ExtractGame;
using bake_extract::ExtractGameLane;
using bake_extract::ExtractJobKind;

namespace {

namespace extract_game_lane_tests {

constexpr uint64 Millisecond = 1'000'000;
constexpr uint64 Budget = 8 * Millisecond;

// 읽을 때마다 조금 가고, 일이 AddTime으로 더 보낸다. 게임 스레드만 읽는다.
uint64 fakeTime = 0;

uint64 FakeNow() noexcept {
    fakeTime += 1'000;
    return fakeTime;
}

void AddTime(uint64 nanoseconds) noexcept {
    fakeTime += nanoseconds;
}

struct Scene {
    Scene() noexcept {
        fakeTime = 0;
        auto made = CancelSource::Create(fixture.env.allocator);
        if (made) {
            token = made.Value().Token();
            stop = Move(made.Value());
        }

        ready = fixture.ready && token.CanBeCancelled();
    }

    Fixture fixture;
    CancelSource stop;
    CancelToken token;
    bool ready = false;
};

void WaitForWork(const ExtractGameLane& lane) noexcept {
    while (!lane.HasWork()) {
        platform::YieldThread();
    }
}

// 끝날 때까지 프레임을 돈다. 일을 한 프레임의 수를 돌려준다.
template <typename Body>
uint32 ServeUntilDone(ExtractGameLane& lane, const TestWorker<Body>& worker) noexcept {
    uint32 frames = 0;
    while (!worker.IsDone()) {
        if (!lane.HasWork()) {
            platform::YieldThread();
            continue;
        }

        ++frames;
        CHECK(lane.Serve(Budget));
    }

    return frames;
}

} // namespace extract_game_lane_tests

} // namespace

using namespace extract_game_lane_tests;

TEST(ExtractGameLane_DirectRunsInPlace) {
    Scene scene;
    REQUIRE(scene.ready);
    ExtractGameLane lane(scene.fixture.GetWorld(), scene.fixture.set);
    bool ran = false;
    CHECK(lane.Run(ExtractJobKind::Setup, [&](ExtractGame& game) noexcept {
        ran = &game.world == &scene.fixture.GetWorld() && &game.packages == &scene.fixture.set;
        return Result<void>::Success();
    }));
    CHECK(ran);
    CHECK(!lane.HasWork());

    // 오류에서 멈춘다.
    usize next = 0;
    auto failed = lane.RunEach(ExtractJobKind::Setup, 5, [&](ExtractGame&, usize index) noexcept {
        CHECK(index == next);
        ++next;
        return index == 2 ? Result<void>::Failure(ErrorCode::CorruptData) : Result<void>::Success();
    });
    CHECK(!failed && failed.Error() == ErrorCode::CorruptData);
    CHECK(next == 3);

    lane.Close();
    auto closed = lane.Run(ExtractJobKind::Setup, [&](ExtractGame&) noexcept {
        next = 0;
        return Result<void>::Success();
    });
    CHECK(!closed && closed.Error() == ErrorCode::Cancelled);
    CHECK(next == 3);
}

// 8 ms 예산에 3 ms짜리 항목은 셋씩이다. 일은 게임 스레드에서 돈다.
TEST(ExtractGameLane_SplitsByBudget) {
    constexpr usize Items = 10;
    Scene scene;
    REQUIRE(scene.ready);
    ExtractGameLane lane(scene.fixture.GetWorld(), scene.fixture.set, Move(scene.stop), &FakeNow);
    REQUIRE(lane.Open());
    const uint64 gameThread = platform::CurrentThreadId();
    usize done = 0;
    bool succeeded = false;
    TestWorker worker([&]() noexcept {
        succeeded = lane.RunEach(ExtractJobKind::ReadMesh, Items,
                                 [&](ExtractGame&, usize index) noexcept {
                                     CHECK(index == done);
                                     CHECK(platform::CurrentThreadId() == gameThread);
                                     ++done;
                                     AddTime(3 * Millisecond);
                                     return Result<void>::Success();
                                 })
                        .IsOk();
    });
    REQUIRE(worker.HasStarted());
    for (usize expected = 3; expected < Items; expected += 3) {
        WaitForWork(lane);
        CHECK(lane.Serve(Budget));
        CHECK(done == expected);
        CHECK(!worker.IsDone());
    }

    CHECK(ServeUntilDone(lane, worker) == 1);
    CHECK(succeeded && done == Items);
    CHECK(lane.Stats().longestKind == ExtractJobKind::ReadMesh);
    CHECK(lane.Stats().longestNanoseconds >= 3 * Millisecond);
    // 할 일이 없으면 아무것도 하지 않는다.
    CHECK(lane.Serve(Budget));
}

// 짧은 일이 여럿이어도 차례와 결과가 같다. 0개짜리와 실패한 일도 다음 일을 막지 않는다.
TEST(ExtractGameLane_RunsJobsInOrder) {
    constexpr uint32 Jobs = 50;
    Scene scene;
    REQUIRE(scene.ready);
    ExtractGameLane lane(scene.fixture.GetWorld(), scene.fixture.set, Move(scene.stop), &FakeNow);
    REQUIRE(lane.Open());
    uint32 sum = 0;
    bool matches = true;
    TestWorker worker([&]() noexcept {
        for (uint32 job = 0; job < Jobs; ++job) {
            const auto ran = lane.Run(ExtractJobKind::ReadComponent, [&](ExtractGame&) noexcept {
                matches = matches && sum == job;
                ++sum;
                return job % 2 == 0 ? Result<void>::Success()
                                    : Result<void>::Failure(ErrorCode::NotFound);
            });
            matches = matches && ran.IsOk() == (job % 2 == 0) && sum == job + 1;
            matches = matches && lane.RunEach(ExtractJobKind::ReadComponent, 0,
                                              [&](ExtractGame&, usize) noexcept {
                                                  matches = false;
                                                  return Result<void>::Success();
                                              });
        }
    });
    REQUIRE(worker.HasStarted());
    CHECK(ServeUntilDone(lane, worker) >= 1);
    CHECK(matches && sum == Jobs);
}

// 기다리던 일은 하지 않고 Cancelled로 돌아가며, 추출의 취소도 켜진다.
TEST(ExtractGameLane_CloseReleasesWaitingJob) {
    Scene scene;
    REQUIRE(scene.ready);
    ExtractGameLane lane(scene.fixture.GetWorld(), scene.fixture.set, Move(scene.stop), &FakeNow);
    REQUIRE(lane.Open());
    bool ran = false;
    ErrorCode first = ErrorCode::None;
    ErrorCode second = ErrorCode::None;
    {
        TestWorker worker([&]() noexcept {
            const auto work = [&](ExtractGame&) noexcept {
                ran = true;
                return Result<void>::Success();
            };
            first = lane.Run(ExtractJobKind::Setup, work).Error();
            second = lane.Run(ExtractJobKind::Setup, work).Error();
        });
        REQUIRE(worker.HasStarted());
        WaitForWork(lane);
        CHECK(!scene.token.IsCancellationRequested());
        lane.Close();
        lane.Close();
    }

    CHECK(!ran && first == ErrorCode::Cancelled && second == ErrorCode::Cancelled);
    CHECK(lane.IsClosed() && scene.token.IsCancellationRequested());
}

// 일 안에서 닫으면 그 항목을 마친 뒤에 돌려보낸다. 남은 항목은 하지 않는다.
TEST(ExtractGameLane_CloseInsideJobFinishesItem) {
    Scene scene;
    REQUIRE(scene.ready);
    ExtractGameLane lane(scene.fixture.GetWorld(), scene.fixture.set, Move(scene.stop), &FakeNow);
    REQUIRE(lane.Open());
    uint32 finished = 0;
    uint32 seen = 0;
    ErrorCode error = ErrorCode::None;
    TestWorker worker([&]() noexcept {
        error = lane.RunEach(ExtractJobKind::Setup, 4,
                             [&](ExtractGame&, usize) noexcept {
                                 lane.Close();
                                 for (uint32 turn = 0; turn < 100; ++turn) {
                                     platform::YieldThread();
                                 }

                                 ++finished;
                                 return Result<void>::Success();
                             })
                    .Error();
        seen = finished;
    });
    REQUIRE(worker.HasStarted());
    CHECK(ServeUntilDone(lane, worker) == 1);
    CHECK(error == ErrorCode::Cancelled && finished == 1 && seen == 1);
}

// Serve가 연 패키지만 닫는다. 바로 하기는 부르는 쪽이 닫는다.
TEST(ExtractGameLane_ServeClosesOnlyItsPackages) {
    constexpr AssetId Opened{Guid{0x4c414e4500000000ull, 1}};
    Scene scene;
    REQUIRE(scene.ready);
    EditorPackageSet& set = scene.fixture.set;
    ExtractGameLane lane(scene.fixture.GetWorld(), set, Move(scene.stop), &FakeNow);
    REQUIRE(lane.Open());
    const auto open = [&](ExtractGame& game) noexcept {
        auto made =
            MakeConstantLitMaterial(game.packages, Opened, "/Game/Ignis/M_Lane", CornellWhite);
        CHECK(game.packages.Find(Opened) != nullptr);
        return made;
    };
    const usize before = set.Count();
    bool succeeded = false;
    {
        TestWorker worker(
            [&]() noexcept { succeeded = lane.Run(ExtractJobKind::ReadMesh, open).IsOk(); });
        REQUIRE(worker.HasStarted());
        (void)ServeUntilDone(lane, worker);
    }

    CHECK(succeeded);
    CHECK(set.Find(Opened) == nullptr && set.Count() == before);

    ExtractGameLane direct(scene.fixture.GetWorld(), set);
    CHECK(direct.Run(ExtractJobKind::ReadMesh, open));
    CHECK(set.Find(Opened) != nullptr);
}

// 파일을 옮기기 전에 창구가 닫히고, 읽던 것이 끝난 뒤에 옮긴다.
TEST(ExtractGameLane_MovingFilesWaitsForReads) {
    Scene scene;
    REQUIRE(scene.ready);
    Fixture& fixture = scene.fixture;
    REQUIRE(fixture.project.files.AddFile("Lane.rasset", {}));
    ExtractGameLane lane(fixture.GetWorld(), fixture.set, Move(scene.stop), &FakeNow);
    REQUIRE(lane.Open());

    bake_bulk::BakeBulk bulk(fixture.env.allocator);
    bulk.state = bake_bulk::BakeBulkState::InFile;
    REQUIRE(bulk.file.path.TryAssign(fixture.project.layout.ContentDirectory(AssetMount::Game)));
    REQUIRE(bulk.file.path.TryAppend("/Lane.rasset"));

    // 파일을 여는 자리에서 창구가 닫힐 때까지 붙든다.
    platform::Atomic<bool> isReading{false};
    fixture.project.files.beforeOpen = Delegate<void()>::CreateLambda([&]() noexcept {
        isReading.Store<platform::MemoryOrder::Release>(true);
        while (!lane.IsClosed()) {
            platform::YieldThread();
        }
    });
    Array<uint8> bytes(fixture.env.allocator);
    ErrorCode first = ErrorCode::None;
    ErrorCode second = ErrorCode::None;
    {
        TestWorker worker([&]() noexcept {
            first = lane.Read(bulk, bytes).Error();
            second = lane.Read(bulk, bytes).Error();
        });
        REQUIRE(worker.HasStarted());
        while (!isReading.Load<platform::MemoryOrder::Acquire>()) {
            platform::YieldThread();
        }

        CHECK(fixture.set.DetachUnder(AssetMount::Game, "Lane.rasset"));
        CHECK(fixture.project.files.OpenHandles() == 0);
    }

    // 빈 파일이라 첫 읽기는 실패하지만 그만둔 것은 아니다.
    CHECK(first != ErrorCode::None && first != ErrorCode::Cancelled);
    CHECK(second == ErrorCode::Cancelled);
}

} // namespace rocks::ignis_extract_test
