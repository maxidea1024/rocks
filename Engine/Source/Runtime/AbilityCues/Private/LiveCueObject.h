#pragma once

#include <Object/Object.h>
#include <Object/ObjectHandle.h>
#include <World/World.h>

namespace rocks::detail {

// object가 살아 있고 곧 사라지지도 않는지다. null이면 거짓이다.
inline bool IsLiveCueObject(World& world, ObjectHandle object) noexcept {
    return !object.IsNull() && !world.IsDestroyRequested(object) &&
           world.Resolve<Object>(object).IsOk();
}

} // namespace rocks::detail
