#pragma once

#include <Object/ObjectHandle.h>
#include <World/World.h>

namespace rocks::bake_extract {

// handle이 살아 있는 T(또는 파생)인지다. 파생을 먼저 가르는 순서는 부르는 쪽이 정한다.
template <class T>
bool IsA(World& world, ObjectHandle handle) noexcept {
    return world.Resolve<T>(handle).IsOk();
}

} // namespace rocks::bake_extract
