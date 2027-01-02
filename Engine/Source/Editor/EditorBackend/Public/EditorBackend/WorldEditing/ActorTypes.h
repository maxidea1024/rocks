#pragma once

#include <Object/TypeLease.h>

namespace rocks::editor {

// HiddenInPicker 타입을 함께 받는지다.
enum class HiddenActorTypes : uint8 {
    Excluded,
    Included
};

// 사용자가 레벨에 놓거나 ChildActorComponent의 자식으로 고를 수 있는 Actor 타입인지다(UE
// OnlyPlaceable). Actor의 파생이고, 추상·폐기 예정·NotPlaceable이 아니다. 고르는 목록은 hidden을
// 기본값으로 두고, 이름이나 메뉴로 타입을 이미 정한 곳은 Included를 준다.
//
// 사용 예:
//   auto lease = types.Acquire(id);
//   if (lease && IsPlaceableActorType(lease.Value())) {
//       // 목록에 더한다.
//   }
ROCKS_EDITORBACKEND_API bool
IsPlaceableActorType(const TypeLease& lease,
                     HiddenActorTypes hidden = HiddenActorTypes::Excluded) noexcept;

} // namespace rocks::editor
