#pragma once

#include <Base/Types.h>
#include <Core/Traits.h>

// 네트워크의 일을 나눠 도는 곳이 모두 거치는 실행기다(Docs/Design/GameNetworking 7.33절).
namespace rocks::net {

enum class NetJobMode : uint8 {
    // 부른 스레드에서 번호 순으로 돈다.
    Serial,
    // 부른 스레드에서 seed가 정한 순서와 worker 번호로 돈다. 순서에 기대는 곳을 시험이 찾는다.
    Shuffled,
    // 다른 스레드 하나에서 번호 순으로 돌고 부른 스레드는 기다린다. 부른 스레드에서만 되는 일을
    // 시험이 찾는다.
    Elsewhere,
};

// 서로 얽히지 않은 일 여럿을 돌린다. 어느 방식이든 결과가 같아야 한다.
//
//   runner.Run(connections.Size(), [&](usize index, uint32 worker) noexcept {
//       connections[index]->BuildPackets(writers[worker]);
//   });
//
// 본문은 TaskLane::Worker로 돌고, 네트워크 할당기는 부른 스레드의 것이다. 본문 안에서 Run을 다시
// 부르면 Fatal이다. 한 스레드가 쓴다.
class ROCKS_NETBASE_API NetJobRunner {
public:
    static constexpr uint32 MaxWorkers = 64;

    void SetSerial() noexcept;
    // workers는 1부터 MaxWorkers까지로 자른다.
    void SetShuffled(uint64 seed, uint32 workers) noexcept;
    void SetElsewhere() noexcept;

    NetJobMode Mode() const noexcept {
        return mode_;
    }

    // 본문이 받는 worker 번호는 이보다 작다. worker마다 둘 것의 수다.
    uint32 WorkerCount() const noexcept {
        return workers_;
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

    uint64 seed_ = 0;
    uint64 runs_ = 0; // Shuffled가 부를 때마다 다른 순서를 쓴다
    uint32 workers_ = 1;
    NetJobMode mode_ = NetJobMode::Serial;
};

} // namespace rocks::net
