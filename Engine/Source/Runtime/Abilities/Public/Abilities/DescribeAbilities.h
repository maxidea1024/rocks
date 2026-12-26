#pragma once

#include <Core/Result.h>
#include <Core/Text/StringBuilder.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;

// 능력 컴포넌트의 지금 상태를 사람이 읽는 영어 글로 out 뒤에 더한다(UE ShowDebug AbilitySystem —
// Docs/Design/Abilities 11.1.1절): 수치와 그것을 바꾸는 효과, 붙은 효과, 받은 능력, 태그. 콘솔 명령
// `game.abilities.dump`와 진단 화면이 쓴다. 게임을 바꾸지 않는다. 글의 모양은 바뀔 수 있으므로
// 프로그램이 읽는 데 쓰지 않는다.
//
// 사용 예:
//   StringBuilder<> text(allocator);
//   if (DescribeAbilities(world, FindAbilitySystem(world, hero), text)) {
//       Log::Info(LogMyGame, "{Abilities}", text.View());
//   }
//
// 오류: 컴포넌트가 없거나 World에 등록되지 않았으면 NotFound, 할당 실패. 실패하면 out은 그대로다.
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_ABILITIES_API Result<void> DescribeAbilities(World& world, ObjectHandle component,
                                                   StringBuilderBase& out) noexcept;

} // namespace rocks
