#pragma once

#include <Platform/Sync.h>

// 끝난 묶음의 목록이다(Docs/Design/ShaderSystem 16.7절 SSD110). 묶음을 맡긴 쪽이 순서와 상관없이
// 먼저 끝난 묶음부터 받아 처리한다. 그래서 오래 걸리는 묶음 하나가 이미 끝난 결과의 저장을 막지
// 않는다.
//
// ticket.completions에 목록을 달아 큐에 넣으면, 묶음이 끝날 때 done을 켜기 전에 목록에 들어간다.
// 목록은 묶음을 소유하지 않고 할당도 하지 않는다(ShaderWorkerTicket::next로 잇는다). 단 묶음의
// done이 모두 켜질 때까지 살아 있어야 한다.
//
// 사용 예:
//   ShaderWorkerCompletions completions;
//   ticket.completions = &completions;             // 묶음마다
//   queue.Post(tickets);
//   for (usize left = count; left > 0;) {
//       for (ShaderWorkerTicket* each = completions.Take(); each != nullptr; --left) {
//           ShaderWorkerTicket* const next = each->next;
//           ShaderWorkerChannel::Wait(*each);      // 끝낸 스레드가 묶음에서 손을 뗄 때까지다
//           ... 결과를 쓴다 ...
//           each = next;
//       }
//   }
namespace rocks::shader {

struct ShaderWorkerTicket;

class ROCKS_SHADERCOMPILER_API ShaderWorkerCompletions final {
public:
    ShaderWorkerCompletions() noexcept = default;
    ShaderWorkerCompletions(const ShaderWorkerCompletions&) = delete;
    ShaderWorkerCompletions& operator=(const ShaderWorkerCompletions&) = delete;

    // 묶음을 끝낸다: 목록이 달려 있으면 넣고 done을 켠다. 기다리던 쪽이 곧 묶음과 목록을 없앨 수
    // 있으므로 부른 쪽은 이 뒤에 ticket을 보지 않는다.
    static void Finish(ShaderWorkerTicket& ticket) noexcept;

    // 끝난 묶음이 하나라도 있을 때까지 기다려 지금까지 쌓인 것을 모두 받는다. 끝난 순서이고
    // next로 이어져 있다(마지막은 null). 맡긴 묶음을 이미 모두 받았으면 부르지 않는다 — 돌아오지
    // 않는다.
    ShaderWorkerTicket* Take() noexcept;

private:
    platform::Mutex mutex_;
    platform::ConditionVariable added_;
    ShaderWorkerTicket* first_ = nullptr;
    ShaderWorkerTicket* last_ = nullptr;
};

} // namespace rocks::shader
