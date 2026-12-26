#pragma once

#include <Abilities/AbilityTargetFilter.h>
#include <Base/InitializerList.h>
#include <Core/Containers/HashSet.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;

namespace detail {

// AbilityTargetFilter로 Actor를 하나씩 거른다(Docs/Design/Abilities 7.3절). unique를 켰으면 앞에서
// 남긴 Actor를 기억한다. world보다 오래 두지 못한다.
class AbilityTargetSieve {
public:
    AbilityTargetSieve(World& world, const AbilityTargetFilter& filter, ObjectHandle self,
                       Allocator& allocator) noexcept;

    // filter를 쓸 수 있는지다. 오류: requiredClass가 등록되지 않은 클래스면 NotFound, Actor의
    // 클래스가 아니면 InvalidArgument.
    Result<void> Check() const noexcept;

    // actor가 남는지다. 떠나기로 한 Actor는 includeLeaving일 때만 남는다. null이면 Actor가 없는
    // 맞은 자리다. 그것은 filter의 self나 requiredClass를 정했으면 맞지 않는 것이다. 오류: 할당
    // 실패.
    Result<bool> Keeps(ObjectHandle actor, bool includeLeaving = false) noexcept;

private:
    bool MatchesSelf(ObjectHandle actor) const noexcept;

    World& world_;
    AbilityTargetFilter filter_;
    ObjectHandle self_;
    HashSet<ObjectHandle> seen_;
};

} // namespace detail

} // namespace rocks
