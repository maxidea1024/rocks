#pragma once

#include <Abilities/AbilityTask.h>
#include <Core/Function.h>
#include <Core/Memory/Allocator.h>

namespace rocks {

// 어떤 상태가 되기를 기다리는 task의 기반이다(Docs/Design/Abilities 7.2절). 시작할 때 이미 그러면
// 바로 부른다. once가 거짓이면 어긋났다가 다시 그렇게 될 때마다 부른다.
//
// 파생은 상태가 바뀌었을 만한 때마다 Review를 부르고, 지금 상태를 Holds로 답한다. Review는 바뀐
// 때만 함수를 부르므로 넉넉히 불러도 된다.
class ROCKS_ABILITIES_API AbilityConditionTask : public AbilityTask {
public:
    using Callback = Function<void()>;

    ~AbilityConditionTask() noexcept override;

protected:
    AbilityConditionTask(Allocator& allocator, Callback&& function, bool once) noexcept;

    // 기다리는 상태가 지금 그런지다. 도는 동안만 묻는다.
    virtual bool Holds() const noexcept = 0;

    // 상태를 다시 본다. 게임 코드를 부를 수 있다.
    void Review() noexcept;

    // 그 사이에 그렇지 않은 때가 있었음을 알린다. 다음 Review가 지금 그러면 다시 부른다. 알림 없이
    // 어긋났다가 돌아온 것을 아는 파생이 부른다.
    void NoteMiss() noexcept {
        met_ = met_ && once_;
    }

    // 마지막으로 본 상태다. 아직 보지 않았으면 거짓이다.
    bool IsMet() const noexcept {
        return met_;
    }

    void Activate() noexcept override;

private:
    Callback callback_;
    bool once_;
    // 마지막으로 본 상태다.
    bool met_ = false;
};

} // namespace rocks
