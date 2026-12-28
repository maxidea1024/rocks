#pragma once

#include <Base/Types.h>
#include <Object/ObjectHandle.h>

namespace rocks {
class World;
} // namespace rocks

namespace rocks::net {

// 두 쪽이 처음부터 갖는 component를 자리 번호로 가리킨다. 1부터 센다. 서버와 클라이언트에서 같은
// 번호가 같은 것이다. actor가 명단이 있는 Level에 놓인 것이거나 prefab으로 만든 것이면
// (World::UsesPlacedIndices) 저장된 component이고 번호는 World::GetPlacedIndex다. 아니면 클래스가
// 선언한 subobject이고 번호는 그 표의 자리에 1을 더한 값이다.

// component의 번호다. 처음부터 있던 것이 아니면 NetComponentState::NotDeclared다. 게임이 다른
// 타입의 것으로 바꾼 자리는 치지 않는다. 받는 쪽의 같은 자리에는 처음 정한 타입이 있다.
uint32 FindDeclared(World& world, ObjectHandle actor, ObjectHandle component) noexcept;

// actor에서 그 번호의 component다. 없으면 null이다.
ObjectHandle DeclaredAt(World& world, ObjectHandle actor, uint32 number) noexcept;

} // namespace rocks::net
