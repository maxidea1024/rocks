#pragma once

#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <ModularGameplay/IInitStateParticipant.h>
#include <ModularGameplay/InitStateParticipation.h>
#include <World/Actor.h>

namespace rocks::modular_gameplay_fixture {

// 스스로 기능 하나를 구현하는 Actor다. 사라질 때 자기 Actor의 기능과 감시를 모두 지운다.
ROCKS_CLASS()
class ROCKS_MODULARGAMEPLAYTESTFIXTURES_API TestInitActor final : public Actor,
                                                                  public IInitStateParticipant {
    ROCKS_GENERATED_BODY()

public:
    explicit TestInitActor(Allocator& allocator) noexcept : Actor(allocator) {
    }

    Result<void> OnAwake() noexcept override;
    void OnDestroy(EndPlayReason reason) noexcept override;

    Name InitFeatureName() const noexcept override {
        return feature;
    }

    // 시험이 깨어나기 전에 정한다. 비면 참여하지 않는다.
    ROCKS_NATIVE() Name feature;
    ROCKS_NATIVE() InitStateParticipation participation;
};

} // namespace rocks::modular_gameplay_fixture
