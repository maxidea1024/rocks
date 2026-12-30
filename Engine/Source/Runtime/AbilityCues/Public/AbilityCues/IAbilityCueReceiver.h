#pragma once

#include <AbilityCues/CueReceiverAnswer.h>
#include <Meta/Annotations.h>

namespace rocks {

struct AbilityCueNotice;

// 자기에게 온 연출 신호를 스스로 내는 Actor다(UE IGameplayCueInterface — Docs/Design/Abilities
// 8.6절). 능력의 몸 Actor만 구현한다. 컴포넌트에는 묻지 않는다.
//
// 사용 예(나무 상자는 맞으면 스스로 흔들린다):
//   CueReceiverAnswer ReceiveAbilityCue(const AbilityCueNotice& notice) noexcept override {
//       if (notice.tag != hitTag_) {
//           return CueReceiverAnswer::PassOn;
//       }
//
//       Shake();
//       return CueReceiverAnswer::Handled;
//   }
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_INTERFACE(NativeOnly)
class ROCKS_ABILITYCUES_API IAbilityCueReceiver {
    ROCKS_GENERATED_BODY()

public:
    // 신호마다 한 번 묻는다. 신호를 낼 차례(LateUpdate)이므로 World를 바꿔도 된다. notice는 부르는
    // 동안만 유효하고, 효과의 문맥과 태그(context, sourceTags, targetTags)는 늘 null이다.
    virtual CueReceiverAnswer ReceiveAbilityCue(const AbilityCueNotice& notice) noexcept = 0;

protected:
    ~IAbilityCueReceiver() = default;
};

} // namespace rocks
