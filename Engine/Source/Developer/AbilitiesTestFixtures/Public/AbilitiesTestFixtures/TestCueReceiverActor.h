#pragma once

#include <AbilityCues/IAbilityCueReceiver.h>
#include <Core/Function.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <World/Actor.h>

namespace rocks::abilities_fixture {

// 자기에게 온 연출 신호를 먼저 받는 Actor다(Docs/Design/Abilities 8.6절).
ROCKS_CLASS()
class ROCKS_ABILITIESTESTFIXTURES_API TestCueReceiverActor final : public Actor,
                                                                   public IAbilityCueReceiver {
    ROCKS_GENERATED_BODY()

public:
    explicit TestCueReceiverActor(Allocator& allocator) noexcept : Actor(allocator) {
    }

    CueReceiverAnswer ReceiveAbilityCue(const AbilityCueNotice& notice) noexcept override {
        return onReceive ? onReceive(notice) : CueReceiverAnswer::PassOn;
    }

    // 비었으면 연출 에셋에 맡긴다.
    ROCKS_NATIVE() Function<CueReceiverAnswer(const AbilityCueNotice&)> onReceive;
};

} // namespace rocks::abilities_fixture
