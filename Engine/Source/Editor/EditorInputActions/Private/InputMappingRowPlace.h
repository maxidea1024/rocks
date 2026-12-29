#pragma once

#include "InputBindingOrder.h"

#include <Base/Guid.h>
#include <Base/Types.h>

namespace rocks::editor {

// 매핑 화면의 줄 하나의 자리다. 액션 묶음의 머리이거나 묶음 안의 매핑이다.
struct InputMappingRowPlace {
    // BaseInputMappings나 프로필 번호다.
    uint32 list = 0;
    Guid action{};
    // 매핑 배열의 번호다(isGroup이면 쓰지 않는다).
    uint32 index = 0;
    // 형제들 사이의 차례다: 목록 안의 묶음, 또는 묶음 안의 매핑.
    uint32 position = 0;
    bool isGroup = false;
    // 화면을 지은 차례다. 다시 지으면 앞의 줄이 적은 번호는 다른 매핑일 수 있다.
    uint64 build = 0;

    friend bool operator==(const InputMappingRowPlace&,
                           const InputMappingRowPlace&) noexcept = default;
};

// moved를 onto의 side에 놓으면 차례가 바뀌는지다(Docs/Design/InputActions 9.4절 8 — UE
// CanAcceptDrop). 묶음은 같은 목록의 묶음끼리, 매핑은 같은 묶음의 매핑끼리만 옮긴다.
// 끄는 사이에 화면을 다시 지었으면 놓지 못한다.
//
// 사용 예:
//   if (CanDropInputMapping(drag->Place(), args.place, side)) { /* 선을 그린다 */ }
constexpr bool CanDropInputMapping(const InputMappingRowPlace& moved,
                                   const InputMappingRowPlace& onto, InputDropSide side) noexcept {
    if (moved.build != onto.build || moved.list != onto.list || moved.isGroup != onto.isGroup ||
        (!moved.isGroup && moved.action != onto.action) || moved.position == onto.position) {
        return false;
    }

    // 바로 앞의 것 아래나 바로 뒤의 것 위는 지금 자리다.
    return side == InputDropSide::Below ? onto.position + 1 != moved.position
                                        : moved.position + 1 != onto.position;
}

} // namespace rocks::editor
