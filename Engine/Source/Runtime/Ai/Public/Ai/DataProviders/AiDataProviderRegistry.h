#pragma once

#include <Ai/DataProviders/AiDataProviderBindContext.h>
#include <Base/Types.h>
#include <Core/Result.h>
#include <Meta/TypeSchema.h>

namespace rocks {

// 프로세스 전역 data provider binder 표의 상한이다(내장 둘은 표 밖).
inline constexpr usize MaxAiDataProviderTypes = 64;

// 게임 provider 설정 형식의 binder를 프로세스 전역 표에 넣는다(Docs/Design/AiRuntime 11.3절,
// AID67). 모듈 등록 때 한 번 부르고 World 종류마다 다시 넣지 않는다. 내장
// AiDataProviderQueryParams·AiDataProviderRandom은 표 밖에 늘 있다. 오류: 0 id·null 함수·내장 형식
// InvalidArgument, 이미 있음 AlreadyExists, 표가 가득 참 CapacityExceeded. 어느 스레드에서도
// 부를 수 있다(표는 잠금으로 지킨다).
//
// 사용 예:
//   (void)RegisterAiDataProvider(TypeIdOf<MyHealthProvider>(), &BindMyHealth);
ROCKS_AI_API Result<void> RegisterAiDataProvider(TypeId type,
                                                 AiDataProviderBindFunction function) noexcept;

// type의 binder를 표에서 뺀다(모듈 해제·시험). 오류: 없음 NotFound.
ROCKS_AI_API Result<void> UnregisterAiDataProvider(TypeId type) noexcept;

// type의 binder다(내장 포함). 없으면 null이다.
ROCKS_AI_API AiDataProviderBindFunction FindAiDataProvider(TypeId type) noexcept;

} // namespace rocks
