#pragma once

#include <Base/Types.h>

namespace rocks {

// 채널 쓰기 하나가 어디에 보이는가다(bit 묶음 — UE bVisibleToGame·bVisibleToCPU·bVisibleToGPU,
// Docs/Design/Plume/12-GameplayIntegration/12.14-Pu11b1ChannelCore.ko.md 12.14.7절). 쓰기마다
// 고른다. None은 쓰기에 줄 수 없다(PUD578).
//
// 사용 예:
//   const PlumeChannelVisibility visibility = PlumeChannelVisibility::Game |
//                                             PlumeChannelVisibility::Cpu;
enum class PlumeChannelVisibility : uint8 {
    None = 0,
    Game = 1u << 0,
    Cpu = 1u << 1,
    Gpu = 1u << 2,
    All = Game | Cpu | Gpu,
};

constexpr PlumeChannelVisibility operator|(PlumeChannelVisibility left,
                                           PlumeChannelVisibility right) noexcept {
    return static_cast<PlumeChannelVisibility>(static_cast<uint8>(left) |
                                               static_cast<uint8>(right));
}

// visibility가 part의 bit를 하나라도 담는가.
constexpr bool PlumeChannelVisibleTo(PlumeChannelVisibility visibility,
                                     PlumeChannelVisibility part) noexcept {
    return (static_cast<uint8>(visibility) & static_cast<uint8>(part)) != 0;
}

// All 밖의 bit가 없는가.
constexpr bool PlumeChannelVisibilityValid(PlumeChannelVisibility visibility) noexcept {
    return (static_cast<uint8>(visibility) & ~static_cast<uint8>(PlumeChannelVisibility::All)) == 0;
}

} // namespace rocks
