#pragma once

#include <Base/Types.h>
#include <Object/ObjectHandle.h>

namespace rocks {
class World;
} // namespace rocks

namespace rocks::net {

// 클래스가 선언한 subobject를 표의 자리로 가리킨다. 서버와 클라이언트에서 같은 자리가 같은 것이다.

// component가 actor의 클래스가 선언한 것이면 그 표의 자리다. 아니면
// NetComponentState::NotDeclared다. 게임이 다른 타입의 것으로 바꾼 자리는 치지 않는다. 받는 쪽의
// 같은 자리에는 클래스가 정한 타입이 있다.
uint32 FindDeclared(World& world, ObjectHandle actor, ObjectHandle component) noexcept;

// actor의 표에서 그 자리의 객체다. 없으면 null이다.
ObjectHandle DeclaredAt(World& world, ObjectHandle actor, uint32 index) noexcept;

} // namespace rocks::net
