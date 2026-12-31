#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Platform/Sync.h>

// 워커 채널 여럿이 함께 쓰는 묶음 큐다(Docs/Design/ShaderSystem 16.7절 SSD108, UE
// FShaderCompileThreadRunnable::PullTasksFromQueue의 공유 대기 목록 대응). 묶음을 채널에 미리 나눠
// 두지 않으므로, 한 채널이 오래 걸리는 묶음을 도는 동안 다른 채널이 남은 묶음을 모두 가져간다.
//
// - 채널은 자리(seat) 하나를 얻고, Next로 묶음을 하나씩 받는다. 자리 번호는 얻은 순서다.
// - 넣은 묶음은 먼저 번호가 작은 빈 자리에 하나씩 바로 간다. 그래서 작은 컴파일은 이미 떠 있는
//   워커를 다시 쓴다. 남은 묶음은 들어온 순서로 기다리고, 먼저 끝난 자리가 맨 앞을 가져간다.
// - 멈춘 자리는 자기에게 온 묶음만 끝낸다. 남은 묶음은 살아 있는 자리의 몫이고, 살아 있는 자리가
//   없으면 멈추는 자리가 마저 끝낸다. 그 뒤에 넣은 묶음은 바로 ShutDown으로 끝난다.
//
// 큐는 묶음을 소유하지 않고 할당도 하지 않는다(자리를 얻을 때만 할당한다). 큐를 쓰는 채널보다 오래
// 살아야 한다.
//
// 사용 예(채널 스레드):
//   ShaderWorkerTicket* ticket = nullptr;
//   while ((ticket = queue.Next(seat, ticket)) != nullptr) { ... 묶음 하나를 돈다 ... }
namespace rocks::shader {

struct ShaderWorkerTicket;

class ROCKS_SHADERCOMPILER_API ShaderWorkerQueue final {
public:
    explicit ShaderWorkerQueue(Allocator& allocator) noexcept;
    ShaderWorkerQueue(const ShaderWorkerQueue&) = delete;
    ShaderWorkerQueue& operator=(const ShaderWorkerQueue&) = delete;

    // 자리 하나를 얻는다. 얻은 때부터 빈 자리다. 오류: 할당 실패 OutOfMemory.
    Result<uint32> Join() noexcept;

    // 자리를 멈춘다. 기다리던 Next는 돌아온다. 여러 번 불러도 된다.
    void Stop(uint32 seat) noexcept;

    // 묶음을 한 번의 잠금 안에서 모두 넣는다(하나씩 넣으면 어느 자리가 받는지가 실행 시간에 따라
    // 달라진다). 순서는 tickets 순서다. 묶음은 done이 켜질 때까지 살아 있어야 한다. 살아 있는
    // 자리가 없으면 out.outcome을 ShutDown으로 두고 바로 끝낸다.
    void Post(Span<ShaderWorkerTicket* const> tickets) noexcept;

    // 이 자리의 다음 묶음을 기다려 받는다. finished는 방금 끝낸 묶음(처음이면 null)이고, 자리가 빈
    // 상태가 된 뒤에 끝낸다(ShaderWorkerCompletions::Finish). 그래서 끝을 기다리던 쪽이 바로 넣은
    // 묶음도 이 자리에 갈 수 있다. null이면 자리가 멈췄고 더 돌 묶음이 없다.
    ShaderWorkerTicket* Next(uint32 seat, ShaderWorkerTicket* finished) noexcept;

private:
    struct Seat {
        // 넣을 때 이 자리에 바로 준 묶음이다.
        ShaderWorkerTicket* assigned = nullptr;
        bool isIdle = true;
        bool isStopping = false;
    };

    bool HasLiveSeat() const noexcept;
    ShaderWorkerTicket* Take(Seat& seat) noexcept;

    platform::Mutex mutex_;
    platform::ConditionVariable changed_;
    Array<Seat> seats_;
    // 기다리는 묶음의 목록이다(ShaderWorkerTicket::next로 잇는다).
    ShaderWorkerTicket* first_ = nullptr;
    ShaderWorkerTicket* last_ = nullptr;
};

} // namespace rocks::shader
