#pragma once

#include <Ai/Eqs/Contexts/EnvQueryRuntimeContext.h>
#include <Base/Types.h>
#include <Core/Result.h>
#include <Meta/TypeSchema.h>

namespace rocks {

// 프로세스 전역 context 표의 상한이다(내장 Querier는 표 밖).
inline constexpr usize MaxEnvQueryContextTypes = 64;

// 게임 context 형식의 실행 객체 공장을 프로세스 전역 표에 넣는다(Docs/Design/AiRuntime 11.5절,
// AID66). 모듈 등록 때 한 번 부르고 World 종류마다 다시 넣지 않는다. 내장 Querier는 표 밖에 늘
// 있고 Item은 표지라 넣지 않는다. 오류: 0 id·null 공장·내장 형식 InvalidArgument, 이미 있음
// AlreadyExists, 표가 가득 참 CapacityExceeded. 어느 스레드에서도 부를 수 있다.
//
// 사용 예:
//   (void)RegisterEnvQueryContext(TypeIdOf<MyPlayerContext>(), &MakeMyPlayerContext);
ROCKS_AI_API Result<void> RegisterEnvQueryContext(TypeId type,
                                                  EnvQueryContextFactory factory) noexcept;

// type의 공장을 표에서 뺀다(모듈 해제·시험). 이미 만든 manager의 실행 객체는 남으므로, 공장을 낸
// 모듈은 그 형식을 쓴 World가 모두 끝난 뒤에 해제한다(계약). 오류: 없음 NotFound.
ROCKS_AI_API Result<void> UnregisterEnvQueryContext(TypeId type) noexcept;

// type의 공장이다(내장 Querier 포함). 없으면 null이다.
ROCKS_AI_API EnvQueryContextFactory FindEnvQueryContext(TypeId type) noexcept;

} // namespace rocks
