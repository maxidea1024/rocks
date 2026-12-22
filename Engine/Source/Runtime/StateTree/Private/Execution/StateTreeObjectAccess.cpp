#include "../StateTreeLog.h"

#include <Object/ObjectRegistry.h>
#include <Object/TypeLease.h>
#include <StateTree/Execution/StateTreeObjectAccess.h>

// 객체 condition의 확인이다(Docs/Design/StateTree 11.11절).
namespace rocks {

namespace {

// 객체가 없는 것은 오류가 아니다. 그 밖의 거부는 쓰는 쪽의 잘못이라 알린다.
StateTreeObjectState FailedState(ErrorCode code) noexcept {
    if (code == ErrorCode::StaleHandle || code == ErrorCode::Destroyed) {
        return StateTreeObjectState::Missing;
    }

    Log::Error(LogStateTree, "State Tree object access failed ({Code})", ErrorCodeName(code));
    return StateTreeObjectState::Denied;
}

} // namespace

StateTreeObjectState StateTreeObjectAccess::Inspect(ObjectHandle object) const noexcept {
    if (object.IsNull()) {
        return StateTreeObjectState::Missing;
    }

    const auto lifecycle = registry_.InspectLifecycle(access_, object);
    if (!lifecycle) {
        return FailedState(lifecycle.Error());
    }

    return lifecycle.Value() == ObjectLifecycle::Alive ? StateTreeObjectState::Alive
                                                       : StateTreeObjectState::Missing;
}

bool StateTreeObjectAccess::IsA(ObjectHandle object, TypeId classType) const noexcept {
    if (!IsValid(object)) {
        return false;
    }

    const auto type = registry_.AcquireType(access_, object);
    if (!type) {
        static_cast<void>(FailedState(type.Error()));
        return false;
    }

    return type.Value().IsA(classType);
}

bool StateTreeObjectAccess::AreSame(ObjectHandle left, ObjectHandle right) const noexcept {
    return left == right || (Inspect(left) == StateTreeObjectState::Missing &&
                             Inspect(right) == StateTreeObjectState::Missing);
}

} // namespace rocks
