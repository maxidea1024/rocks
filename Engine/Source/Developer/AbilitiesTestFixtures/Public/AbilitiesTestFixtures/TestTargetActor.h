#pragma once

#include <Abilities/AbilityTargetActor.h>
#include <AbilitiesTestFixtures/TestTargetCall.h>
#include <Base/InitializerList.h>
#include <Base/Types.h>
#include <Core/Function.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <Object/ObjectHandle.h>

namespace rocks::abilities_fixture {

// 게임이 만든 조준 Actor다. 정해 둔 target을 고르고, 받은 호출을 센다.
ROCKS_CLASS()
class ROCKS_ABILITIESTESTFIXTURES_API TestTargetActor final : public AbilityTargetActor {
    ROCKS_GENERATED_BODY()

public:
    explicit TestTargetActor(Allocator& allocator) noexcept;
    ~TestTargetActor() noexcept;

    uint32 Calls(TestTargetCall call) const noexcept {
        return calls[static_cast<usize>(call)];
    }

    // null이거나 거르기를 지나지 못하면 아무것도 고르지 않는다.
    ROCKS_NATIVE() ObjectHandle target {};
    // AcceptsTarget이 거절할 Actor다.
    ROCKS_NATIVE() ObjectHandle refused {};
    ROCKS_NATIVE() bool confirms = true;
    // CollectTargets가 돌려줄 오류다.
    ROCKS_NATIVE() ErrorCode failure = ErrorCode::None;
    // 호출을 센 뒤 부른다.
    ROCKS_NATIVE() Function<void(TestTargetCall)> hook;
    ROCKS_NATIVE() uint32 calls[6] = {};

    Result<void> OnAwake() noexcept override;
    void OnEnable() noexcept override;

protected:
    void OnStartTargeting() noexcept override;
    void OnStopTargeting() noexcept override;
    void OnAim() noexcept override;
    bool CanConfirm() const noexcept override;
    bool AcceptsTarget(ObjectHandle actor) const noexcept override;
    Result<void> CollectTargets(AbilityTargetData& targets) noexcept override;

private:
    void Tell(TestTargetCall call) noexcept;
};

} // namespace rocks::abilities_fixture
