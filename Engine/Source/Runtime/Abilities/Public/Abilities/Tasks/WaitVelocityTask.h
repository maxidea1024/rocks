#pragma once

#include <Abilities/AbilityTask.h>
#include <Abilities/Tasks/AbilityConditionTask.h>
#include <Base/InitializerList.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectHandle.h>

namespace rocks {

// 몸 Actor가 한쪽으로 빨라지기를 기다린다(UE UAbilityTask_WaitVelocityChange —
// Docs/Design/Abilities 7.2절). 이미 그러면 Start 안에서 부르고, 그 뒤로는 프레임마다 이동이 끝난
// 다음에 본다.
//
// 사용 예(점프한 뒤 떨어지기 시작하면 활공한다):
//   (void)WaitVelocityTask::Start(*this, {.direction = Vec3d(0.0, 0.0, -1.0), .minimumSpeed
//   = 10.0},
//                                 [this]() noexcept { Glide(); });
class ROCKS_ABILITIES_API WaitVelocityTask final : public AbilityConditionTask {
public:
    struct Options {
        // 볼 방향이다. 길이는 보지 않는다.
        Vec3d direction{};
        // 속도의 direction 쪽 성분이 이보다 커야 한다(cm/s).
        double minimumSpeed = 0.0;
        // 거짓이면 능력이 끝날 때까지 그렇게 될 때마다 부른다.
        bool once = true;
    };

    // 오류: direction이 0이거나 유한하지 않은 값이면 InvalidArgument, 몸에 MovementComponent가
    // 없으면 NotFound, 나머지는 AbilityTask::StartNew와 같다.
    template <class Call>
    static Result<SharedPtr<WaitVelocityTask>> Start(Ability& ability, const Options& options,
                                                     Call&& function) noexcept {
        return StartNew<WaitVelocityTask>(ability, Forward<Call>(function), options);
    }

    // Start만 부른다.
    WaitVelocityTask(Allocator& allocator, Callback&& function, const Options& options) noexcept;

    StringView DebugName() const noexcept override {
        return "WaitVelocityTask";
    }

private:
    Result<void> Prepare() noexcept override;
    void OnTimer() noexcept override;
    bool Holds() const noexcept override;
    // direction 쪽 속도다. 컴포넌트가 사라졌으면 비었다.
    Optional<double> ReadSpeed(World& world) const noexcept;

    // direction은 단위 벡터로 바꿔 둔다.
    Options options_;
    ObjectHandle movement_{};
};

} // namespace rocks
