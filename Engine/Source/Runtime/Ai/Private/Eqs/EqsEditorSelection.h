#pragma once

#include <Object/ObjectHandle.h>

namespace rocks {

class World;

namespace detail {

// 레벨 에디터가 actor를 골랐는지다. 에디터는 고른 Actor의 component에 표시를 남기므로 하나라도
// 표시가 있으면 참이다. 렌더 장면이 없는 World에서는 거짓이다.
bool IsSelectedInEditor(World& world, ObjectHandle actor) noexcept;

} // namespace detail

} // namespace rocks
