#pragma once

#include <Base/Types.h>
#include <Core/Traits.h>

namespace rocks {
class WorkerScheduler;
} // namespace rocks

// 네트워크의 일을 나눠 도는 곳이 모두 거치는 실행기다(Docs/Design/GameNetworking 7.33절).
namespace rocks::net {

enum class NetJobMode : uint8 {
    // 부른 스레드와 SetWorkers가 준 worker가 나눠 돈다. worker가 없으면 Serial과 같다. 평소의
    // 것이다.
    Parallel,
    // 부른 스레드에서 번호 순으로 돈다.
    Serial,
    // 부른 스레드에서 seed가 정한 순서와 worker 번호로 돈다. 순서에 기대는 곳을 시험이 찾는다.
    Shuffled,
    // 다른 스레드 하나에서 번호 순으로 돌고 부른 스레드는 기다린다. 부른 스레드에서만 되는 일을
    // 시험이 찾는다.
    Elsewhere,
};

// Run 하나를 돈 결과다.
struct NetJobTimes {
    // 본문에서 보낸 시간을 스레드마다 더한 것이다.
    uint64 workNs = 0;
    // 부른 스레드가 Run에서 보낸 시간이다. 이것을 빼고 workNs를 더하면 그 일을 둘러싼 구간이 쓴 CPU
    // 시간이다.
    uint64 elapsedNs = 0;
    // 가장 많을 때 함께 돌던 스레드의 수다. 돈 것이 없으면 0이다.
    uint32 workers = 0;
    // 부동소수점 환경이 정한 것과 달라 고쳐 돈 횟수다. 0이 아니면 무엇인가가 그 스레드의 환경을
    // 바꿔 놓았다.
    uint32 repaired = 0;

    // 잇달아 돈 것을 하나로 모은다.
    void Add(const NetJobTimes& other) noexcept {
        workNs += other.workNs;
        elapsedNs += other.elapsedNs;
        workers = other.workers > workers ? other.workers : workers;
        repaired += other.repaired;
    }
};

// 서로 얽히지 않은 일 여럿을 돌린다. 어느 방식이든 결과가 같아야 한다.
//
//   runner.Run(connections.Size(), [&](usize index, uint32 worker) noexcept {
//       connections[index]->BuildPackets(writers[worker]);
//   });
//
// 본문은 정한 부동소수점 환경(platform::RunWithDeterministicFloatingPoint)에서 TaskLane::Worker로
// 돌고, 네트워크 할당기는 부른 스레드의 것이다(그래서 여러 스레드를 받는
// 할당기여야 한다). 본문 안에서 Run을 다시 부르면 Fatal이다. Run은 할당하지 않는다. 한 스레드가
// 쓴다.
class ROCKS_NETBASE_API NetJobRunner {
public:
    static constexpr uint32 MaxWorkers = 64;

    // Parallel이 나눠 줄 scheduler다. nullptr이면 부른 스레드가 모두 한다. 빌리는 것이라 그
    // scheduler가 끝나기 앞에 nullptr로 되돌린다. worker의 수는 이때 읽는다. 다른 방식에서는 적어
    // 두기만 한다.
    void SetWorkers(WorkerScheduler* scheduler) noexcept;

    void SetParallel() noexcept;
    void SetSerial() noexcept;
    // workers는 1부터 MaxWorkers까지로 자른다.
    void SetShuffled(uint64 seed, uint32 workers) noexcept;
    void SetElsewhere() noexcept;

    NetJobMode Mode() const noexcept {
        return mode_;
    }

    // 본문이 받는 worker 번호는 이보다 작다. worker마다 둘 것의 수다.
    uint32 WorkerCount() const noexcept;

    // 마지막 Run의 것이다.
    const NetJobTimes& LastTimes() const noexcept {
        return times_;
    }

    // [0, count)의 번호마다 body(usize index, uint32 worker)를 한 번씩 부르고, 모두 끝나면
    // 돌아온다. 같은 worker 번호로 둘이 함께 불리지 않는다.
    template <class Body>
    void Run(usize count, Body&& body) noexcept {
        using Stored = RemoveReferenceT<Body>;
        RunErased(count, const_cast<void*>(static_cast<const void*>(&body)),
                  [](void* object, usize index, uint32 worker) noexcept {
                      (*static_cast<Stored*>(object))(index, worker);
                  });
    }

    // 이 스레드가 지금 본문 안인지다.
    static bool IsInJob() noexcept;

    // 본문 안이면 Fatal이다. 모두가 함께 쓰는 것을 고치는 함수가 처음에 부른다. message는 무엇을
    // 어디서 부르면 안 되는지다.
    static void RequireOutsideJob(const char* message) noexcept;

    // 본문 안인데 이 본문이 받은 번호가 worker가 아니면 Fatal이다. worker마다 둔 것을 쓰는 함수가
    // 처음에 부른다. 번호를 잘못 넘기면 함께 도는 다른 본문의 것을 고친다.
    static void RequireWorker(uint32 worker, const char* message) noexcept;

private:
    using Invoke = void (*)(void* body, usize index, uint32 worker) noexcept;

    void RunErased(usize count, void* body, Invoke invoke) noexcept;

    WorkerScheduler* scheduler_ = nullptr;
    NetJobTimes times_;
    uint64 seed_ = 0;
    uint64 runs_ = 0; // Shuffled가 부를 때마다 다른 순서를 쓴다
    uint32 parallelWorkers_ = 1;
    uint32 shuffledWorkers_ = 1;
    NetJobMode mode_ = NetJobMode::Parallel;
};

// Run 하나에서 본문 하나만 써야 하는 것(연결 하나의 상태)에 둔다. 다른 본문이 들어오면 Fatal이다.
// 함께 돌지 않아도 드러나므로 Serial에서도 찾는다.
//
//   void Write(Connection& connection) noexcept {
//       connection.claim.Take("Two jobs wrote one connection");
//
// 본문 밖에서 부르면 아무것도 하지 않는다.
class ROCKS_NETBASE_API NetJobClaim {
public:
    void Take(const char* message) noexcept;

    // 본문 밖이거나, 이 본문이 Take한 것인가. 다른 본문이 쓰고 있을 수 있는 것을 읽기 앞에 본다.
    bool IsMine() const noexcept;

private:
    uint64 job_ = 0;
};

} // namespace rocks::net
