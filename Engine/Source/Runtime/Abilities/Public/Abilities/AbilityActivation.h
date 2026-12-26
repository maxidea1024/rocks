#pragma once

#include <Abilities/AbilityFailure.h>
#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 능력을 시작시킨 결과다(Docs/Design/Abilities 6.4절).
ROCKS_ENUM(ScriptType)
enum class AbilityActivationOutcome : uint8 {
    // 게임의 사정으로 시작하지 않았다. 까닭은 AbilityFailure다.
    Refused,
    // 시작했다. 시작하는 함수 안에서 이미 끝났을 수도 있다.
    Started,
    // 이 능력의 함수 안에서 스스로를 다시 시작시켰다. 그 함수가 끝난 뒤에 시작을 시도하고, 결과는
    // 알림으로 온다. 그 사이에 능력을 빼면 시작하지 않고 Removed만 온다.
    Deferred,
};

// 능력을 시작시킨 결과와 까닭이다(Docs/Design/Abilities 6.4절).
//
// 사용 예:
//   const auto activated = abilities.TryActivate(dash_);
//   if (activated && !activated.Value().IsStarted()) { ShowReason(activated.Value().failure); }
struct AbilityActivation {
    constexpr bool IsStarted() const noexcept {
        return outcome == AbilityActivationOutcome::Started;
    }

    AbilityActivationOutcome outcome = AbilityActivationOutcome::Refused;
    // Refused일 때만 정해진다.
    AbilityFailure failure = AbilityFailure::None;
};

} // namespace rocks
