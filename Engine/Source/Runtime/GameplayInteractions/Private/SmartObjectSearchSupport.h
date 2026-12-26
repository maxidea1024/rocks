#pragma once

#include <Core/Result.h>
#include <Object/InstancedStruct.h>
#include <Object/ObjectHandle.h>
#include <SmartObjects/SmartObjectClaimHandle.h>
#include <SmartObjects/SmartObjectRequestFilter.h>
#include <SmartObjects/SmartObjectSlotHandle.h>
#include <SmartObjects/SmartObjectSubsystem.h>
#include <Tags/Tag.h>
#include <Tags/TagQuery.h>

// 자리를 찾고 예약하는 behavior tree task, EQS 생성기, 스크립트가 같이 쓰는
// 것이다(Docs/Design/SmartObject 6.4·7장).
namespace rocks {

class World;

// 비어 있는 out에 source를 복사한다.
Result<void> CopyTagQuery(const tags::TagQuery& source, tags::TagQuery& out) noexcept;
Result<void> CopyRequestFilter(const SmartObjectRequestFilter& source,
                               SmartObjectRequestFilter& out) noexcept;

// owner가 Controller면 그 Pawn이고, 아니면 owner 그대로다. Pawn이 없는 Controller면 null이다.
ObjectHandle SmartObjectUserOf(World& world, ObjectHandle owner) noexcept;

// actor가 가진 태그를 out에 넣는다. 태그를 가질 수 없는 Actor면 빈다.
Result<void> CopyOwnedTags(World& world, ObjectHandle actor, tags::TagSet& out) noexcept;

// 자리의 사용자 값 SmartObjectActorUser{actor}다. actor가 null이면 빈 값이다.
Result<InstancedStruct<>> MakeSmartObjectActorUser(World& world, ObjectHandle actor) noexcept;

// slots의 앞에서부터 actor의 이름으로 예약해 보고 처음 된 것을 준다. 하나도 안 되면 빈 값이다. 그
// 사이 남이 예약하거나 꺼지거나 없어진 자리는 건너뛴다. 오류: 할당 실패, 찾는 동안 불렀으면
// Busy(Error 로그는 저장소가 남긴다), World가 끝나는 중이면 ShuttingDown.
Result<SmartObjectClaimHandle> ClaimFirstSlot(World& world, SmartObjectSubsystem& objects,
                                              ObjectHandle actor,
                                              Span<const SmartObjectSlotHandle> slots,
                                              SmartObjectClaimPriority priority) noexcept;

} // namespace rocks
