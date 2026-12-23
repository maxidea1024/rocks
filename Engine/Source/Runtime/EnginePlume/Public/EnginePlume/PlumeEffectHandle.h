#pragma once

#include <Base/Types.h>

namespace rocks {

// PlumeWorldSubsystem이 효과(인스턴스 하나) 기록에 주는 번호다(Docs/Design/Plume/08-Simulation/
// 08.22-Pu5hWorldAndComponent.ko.md 8.22.11절). 번호와 세대로 이루어지고, 효과를 지우거나 World
// 끝 정리를 하면 세대가 올라 옛 handle은 "효과 없음"이 된다(낡은 포인터 대신).
//
// 사용 예:
//   PlumeEffectHandle effect = subsystem.AddEffect(data, 0, owner, {}).Value();
//   if (PlumeSystemInstance* instance = subsystem.FindInstance(effect)) { ... }
//
// 수명: 값 타입이다. 기본값(세대 0)은 어느 효과도 가리키지 않는다.
struct PlumeEffectHandle {
    uint32 index = 0;
    uint32 generation = 0;

    constexpr bool IsNull() const noexcept {
        return generation == 0;
    }

    friend constexpr bool operator==(const PlumeEffectHandle&,
                                     const PlumeEffectHandle&) noexcept = default;
};

} // namespace rocks
