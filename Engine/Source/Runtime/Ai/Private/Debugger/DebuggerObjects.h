#pragma once

#include <Core/Text/Name.h>
#include <GameplayDebugger/GameplayDebuggerLine.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;

namespace detail {

// AI 디버거 항목이 함께 쓰는 조회다(Docs/Design/AiRuntime 15장).

// pawn을 조종하는 Controller다. 없거나 Pawn이 아니면 null이다.
ObjectHandle ControllerOf(World& world, ObjectHandle pawn) noexcept;
// pawn을 조종하는 AiController다. 다른 Controller면 null이다.
ObjectHandle AiControllerOf(World& world, ObjectHandle pawn) noexcept;

// object의 이름("Guard#12")을 값의 색으로 붙인다.
void AddObjectName(World& world, ObjectHandle object, GameplayDebuggerLine& line) noexcept;
// name을 값의 색으로 붙인다.
void AddName(World& world, Name name, GameplayDebuggerLine& line) noexcept;

} // namespace detail
} // namespace rocks
