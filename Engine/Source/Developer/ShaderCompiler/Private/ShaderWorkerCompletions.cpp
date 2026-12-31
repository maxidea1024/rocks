#include <ShaderCompiler/ShaderWorkerCompletions.h>

#include <ShaderCompiler/ShaderWorkerChannel.h>

// 끝난 묶음의 목록(Docs/Design/ShaderSystem 16.7절 SSD110)이다. 규칙은 공개 헤더 주석을 따른다.
namespace rocks::shader {

void ShaderWorkerCompletions::Finish(ShaderWorkerTicket& ticket) noexcept {
    if (ShaderWorkerCompletions* const list = ticket.completions; list != nullptr) {
        platform::LockGuard lock(list->mutex_);
        ticket.next = nullptr;
        if (list->last_ != nullptr) {
            list->last_->next = &ticket;
        } else {
            list->first_ = &ticket;
        }

        list->last_ = &ticket;
        list->added_.NotifyAll();
    }

    // 목록의 잠금을 놓은 뒤에 켠다. 받는 쪽은 done을 기다린 뒤에야 목록을 없앤다.
    ticket.done.Signal();
}

ShaderWorkerTicket* ShaderWorkerCompletions::Take() noexcept {
    platform::LockGuard lock(mutex_);
    while (first_ == nullptr) {
        (void)added_.Wait(mutex_);
    }

    ShaderWorkerTicket* const taken = first_;
    first_ = nullptr;
    last_ = nullptr;
    return taken;
}

} // namespace rocks::shader
