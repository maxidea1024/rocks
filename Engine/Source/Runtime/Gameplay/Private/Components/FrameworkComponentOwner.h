#pragma once

#include <Core/Diagnostics/Log.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Gameplay/GameplayTypes.h>
#include <World/Component.h>
#include <World/World.h>

namespace rocks::detail {

// component의 소유 Actor가 Owner인지 본다(Docs/Design/ModularGameplay 2.2절). 아니면 이유를 Error로
// 남기고 InvalidArgument다. 쓰는 .cpp는 Owner의 생성 헤더를 include한다.
//
// 사용 예:
//   return detail::CheckFrameworkOwner<Pawn>(*this, "Pawn");
template <class Owner>
Result<void> CheckFrameworkOwner(const Component& component, StringView ownerName) noexcept {
    const ObjectHandle owner = component.GetOwner();
    if (component.GetWorld().With<Owner>(owner, [](Owner&) noexcept {})) {
        return Result<void>::Success();
    }

    const TypeLease type = component.GetType();
    const TypeSchema& schema = type.Schema();
    const Span<const char> name = schema.toolName.Size() != 0 ? schema.toolName : schema.name;
    Log::Error(LogGameplay,
               "{Type} (object #{Slot}) belongs on a {Owner}, but actor #{Actor} is not one; the "
               "component was not registered",
               StringView(name.Data(), name.Size()), component.Handle().slot, ownerName,
               owner.slot);
    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

} // namespace rocks::detail
