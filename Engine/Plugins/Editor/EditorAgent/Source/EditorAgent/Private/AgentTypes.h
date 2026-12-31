#pragma once

#include <Core/Text/StringBuilder.h>
#include <Object/TypeLease.h>
#include <Object/TypeRegistry.h>

namespace rocks::editor {

// 에이전트가 만들 수 있는 타입인지다. 배치 패널과 같은 규칙이다: abstract·deprecated가 아니고,
// Actor면 배치할 수 있다고 적힌 타입이다.
bool IsAgentCreatable(const TypeLease& type, TypeId base) noexcept;
// base에서 나온 만들 수 있는 타입 가운데 이름에 text가 든 것을 쉼표로 이어 쓴다. 쓴 수를 돌려준다.
usize WriteAgentTypes(TypeRegistry& types, TypeId base, StringView text, usize limit,
                      StringBuilderBase& out) noexcept;
// 타입의 도구 이름이다.
StringView AgentTypeName(const TypeLease& type) noexcept;

} // namespace rocks::editor
