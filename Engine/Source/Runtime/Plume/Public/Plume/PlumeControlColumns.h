#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Plume/PlumeDataSetLayout.h>
#include <Plume/PlumeTypeId.h>

// 시스템 인스턴스 layout에서 런타임이 읽는 제어 열을 찾는 규칙이다(UE
// SystemExecutionStateAccessor·EmitterExecutionStateAccessors·EmitterSpawnInfoAccessors).
// 컴파일 결합(06.12.11절)이 이 규칙으로 번호를 고르고, 결과 읽기가 같은 규칙으로 다시 만들어
// 저장 번호와 정확히 같은지 본다(06.12.23절 — 다른 이미터 열·빠진 열은 CorruptData).
// - 시스템 실행 상태: 이름 `System.ExecutionState`, 타입 PlumeExecutionState.
// - 이미터 실행 상태: 이름 `<이미터>.ExecutionState`, 타입 PlumeExecutionState.
// - 이미터 생성 정보: 이름이 `<이미터>.`로 시작하고 타입이 PlumeSpawnInfo인 열 전부(layout 차례).
// 이름 비교는 layout 이름처럼 ASCII 대소문자를 가리지 않는다(PlumeDataSetLayout::FindVariable).
//
// 사용 예:
//   const int32 state = PlumeFindEmitterStateColumn(layout, "Fire", stateType);
//   if (state == PlumeNoControlColumn) { /* 상태 열이 없다 — 결합 경고 */ }
namespace rocks {

// 열이 없음을 뜻하는 번호다(결과 형식의 -1).
inline constexpr int32 PlumeNoControlColumn = -1;
inline constexpr StringView PlumeSystemExecutionStateName = "System.ExecutionState";
inline constexpr StringView PlumeExecutionStateSuffix = ".ExecutionState";

// System.ExecutionState 열 번호다(이름이 없거나 타입이 stateType이 아니면 PlumeNoControlColumn).
ROCKS_PLUME_API int32 PlumeFindSystemStateColumn(const PlumeDataSetLayout& layout,
                                                 PlumeTypeId stateType) noexcept;

// `<emitterName>.ExecutionState` 열 번호다(없거나 타입이 다르면 PlumeNoControlColumn).
ROCKS_PLUME_API int32 PlumeFindEmitterStateColumn(const PlumeDataSetLayout& layout,
                                                  StringView emitterName,
                                                  PlumeTypeId stateType) noexcept;

// emitterName의 생성 정보 열 번호를 layout 차례로 out 뒤에 붙인다. 오류: OutOfMemory.
ROCKS_PLUME_API Result<void> PlumeCollectSpawnInfoColumns(const PlumeDataSetLayout& layout,
                                                          StringView emitterName,
                                                          PlumeTypeId spawnInfoType,
                                                          Array<int32>& out) noexcept;

} // namespace rocks
