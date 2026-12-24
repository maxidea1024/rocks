#pragma once

#include <Abilities/AbilityTask.h>
#include <Abilities/MovementModeChange.h>
#include <Base/InitializerList.h>
#include <Core/Delegate.h>
#include <Core/Function.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectHandle.h>

namespace rocks {

// 몸 Character의 이동 모드가 바뀌기를 기다린다(UE UAbilityTask_WaitMovementModeChange —
// Docs/Design/Abilities 7.2절). 이미 그 모드여도 시작할 때는 부르지 않는다.
//
// 사용 예(뛰어올라 내려찍는다. 땅에 닿으면 터진다):
//   (void)WaitMovementModeTask::Start(
//       *this, {.mode = MovementMode::Walking},
//       [this](const MovementModeChange&) noexcept { Slam(); });
class ROCKS_ABILITIES_API WaitMovementModeTask final : public AbilityTask {
public:
    using Callback = Function<void(const MovementModeChange& change)>;

    struct Options {
        // 이 모드가 된 것만 듣는다. 비면 모든 변화다.
        // NavWalking은 Character가 Walking으로 바꾸므로 오지 않는다.
        Optional<MovementMode> mode{};
        // 참이면 한 번 듣고 끝난다.
        bool once = true;
    };

    // 오류: 몸이 Character가 아니거나 이동 컴포넌트가 없으면 NotFound, 나머지는
    // AbilityTask::StartNew와 같다.
    template <class Call>
    static Result<SharedPtr<WaitMovementModeTask>> Start(Ability& ability, const Options& options,
                                                         Call&& function) noexcept {
        return StartNew<WaitMovementModeTask>(ability, Forward<Call>(function), options);
    }

    // Start만 부른다.
    WaitMovementModeTask(Allocator& allocator, Callback&& function,
                         const Options& options) noexcept;

    StringView DebugName() const noexcept override {
        return "WaitMovementModeTask";
    }

private:
    Result<void> Prepare() noexcept override;
    void OnDestroy(bool ownerFinished) noexcept override;
    void OnChange() noexcept;

    Callback callback_;
    Options options_;
    ObjectHandle character_{};
    DelegateHandle subscription_{};
    // now가 마지막으로 본 모드다.
    MovementModeChange last_{};
    // 더 듣지 않는다. 한 번만 듣는 task의 함수가 모드를 또 바꿔도 다시 부르지 않는다.
    bool closed_ = false;
};

} // namespace rocks
