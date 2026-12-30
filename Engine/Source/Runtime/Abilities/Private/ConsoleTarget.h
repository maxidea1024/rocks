#pragma once

#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;

namespace detail {

// 콘솔 명령이 다룰 능력 컴포넌트를 찾는다(Docs/Design/Abilities 11.1.2절). actor는 "Hero#12",
// "#12", 클래스 이름 "Hero" 가운데 하나다. 네임스페이스는 써도 되고 빼도 되며 대소문자를 가리지
// 않는다. 비었으면 첫 로컬 플레이어의 Pawn이고, 거기 없으면 그 PlayerState다. 없거나 여럿이면 out에
// 알리고 null이다.
ObjectHandle FindConsoleTarget(World& world, StringView actor, StringBuilderBase& out) noexcept;

} // namespace detail
} // namespace rocks
