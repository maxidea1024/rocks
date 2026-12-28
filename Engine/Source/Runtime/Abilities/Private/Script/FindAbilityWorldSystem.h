#pragma once

#include <Object/ObjectHandle.h>

namespace rocks {

class World;

namespace detail {

// world의 AbilityWorldSystem이다. 스크립트가 아직 쓰지 않았으면 만든다. 스크립트가 없는 World이거나
// World가 끝났으면 null이다.
ObjectHandle FindAbilityWorldSystem(World& world) noexcept;

} // namespace detail
} // namespace rocks
