#pragma once

#include <AbilitiesTestFixtures/TestCueActorCall.h>
#include <Abilities/AbilityCueParameters.h>
#include <AbilityCues/AbilityCueActor.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <Object/ObjectHandle.h>

namespace rocks::abilities_fixture {

// 불린 함수마다 TestCueProbe::onActor에 알리는 연출 Actor다.
ROCKS_CLASS()
class ROCKS_ABILITIESTESTFIXTURES_API TestCueActor final : public AbilityCueActor {
    ROCKS_GENERATED_BODY()

public:
    explicit TestCueActor(Allocator& allocator) noexcept;
    ~TestCueActor() noexcept;

    Result<void> OnAwake() noexcept override;
    void OnEnable() noexcept override;
    void OnDisable() noexcept override;
    void OnDestroy(EndPlayReason reason) noexcept override;

protected:
    void OnCueStarted(ObjectHandle target,
                      const AbilityCueParameters& parameters) noexcept override;
    void OnCueActive(ObjectHandle target, const AbilityCueParameters& parameters) noexcept override;
    void OnCueExecuted(ObjectHandle target,
                       const AbilityCueParameters& parameters) noexcept override;
    void OnCueRemoved(ObjectHandle target,
                      const AbilityCueParameters& parameters) noexcept override;
    bool OnRecycle() noexcept override;

private:
    void Tell(TestCueActorCall call, ObjectHandle target = {},
              const AbilityCueParameters& parameters = {}) noexcept;
};

} // namespace rocks::abilities_fixture
