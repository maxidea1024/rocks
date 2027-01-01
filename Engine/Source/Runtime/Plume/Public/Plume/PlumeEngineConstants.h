#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Plume/PlumeEngineConstant.h>
#include <Plume/PlumeTypeId.h>

// 엔진 상수 표다(Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md 6.12.4절 읽기 규칙 4). UE
// FNiagaraConstants::Init의 SystemParameters 51개와 같은 이름·타입·순서이고, 끝에 UE 번역기가 외부
// 상수로 다루는 보간 생성 값 둘(Emitter.SpawnInterval·Emitter.InterpSpawnStartDt — 08.18.3절)을
// 더하고, 시뮬레이션 단계 반복 정보 넷(Engine.SimulationStage.* — 08.32.6절 PUD513)을 끝에 더한
// 57개다. 컴파일러는 이 표로 엔진 상수 타입을 검사하고, 런타임은 같은 표로 값을 채운다.
//
// 사용 예:
//   if (const PlumeEngineConstant* constant = FindPlumeEngineConstant(name)) {
//       auto type = PlumeEngineConstantType(*constant);
//       if (type && type.Value() != readType) { /* ConstantTypeMismatch */ }
//   }
namespace rocks {

inline constexpr usize PlumeEngineConstantCount = 57;

// 표 전체다(UE 순서). 프로세스 끝까지 유효하다.
ROCKS_PLUME_API Span<const PlumeEngineConstant> PlumeEngineConstants() noexcept;

// 이름으로 찾는다(byte 비교 — 매개변수 이름은 대소문자를 구별한다). 없으면 nullptr다.
ROCKS_PLUME_API const PlumeEngineConstant* FindPlumeEngineConstant(StringView name) noexcept;

// 상수의 타입이다. 엔진 타입(PlumeEngineTypes.h — 실행 상태·이미터 번호·enum 타입)이면 먼저
// 등록한다 (RegisterPlumeEngineTypes — 같은 정의 재등록은 같은 번호). 오류: 엔진 타입 등록
// 실패(OutOfMemory· CapacityExceeded), 표의 타입 이름을 찾지 못하면 NotFound(표 결함).
ROCKS_PLUME_API Result<PlumeTypeId>
PlumeEngineConstantType(const PlumeEngineConstant& constant) noexcept;

} // namespace rocks
