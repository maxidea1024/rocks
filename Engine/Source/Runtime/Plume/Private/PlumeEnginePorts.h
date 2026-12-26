#pragma once

#include <Base/Types.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Meta/TypeSchema.h>
#include <Plume/PlumePortClassDesc.h>
#include <Plume/PlumeTypeId.h>

// Plume 모듈의 엔진 포트(커브 포트 다섯) 등록이다(Docs/Design/Plume/09-DataPorts/
// 09.11-Pu8eCurvePorts.ko.md 9.11.7절 — PUD271). 공개 API가 아니다. 찾기(PlumeTypeRegistry::Find·
// PlumePortRegistry::FindByObjectType·Register)가 처음 필요할 때 부른다.
namespace rocks::detail {

// 엔진 포트 다섯을 등록한다. 멱등이고(같은 서술이면 기존 타입) 어느 스레드에서도 부를 수 있다.
// 실패(할당 실패·상한)는 굳지 않는다(다음 호출이 다시 한다).
Result<void> RegisterPlumeEnginePorts() noexcept;

// name이 엔진 포트 이름(ASCII 대소문자 무시)인가. 공개 등록의 이름 예약에 쓴다.
bool IsPlumeEnginePortName(StringView name) noexcept;

// objectType이 엔진 포트 class인가.
bool IsPlumeEnginePortClass(TypeId objectType) noexcept;

// 엔진 포트 하나를 등록한다(PlumePortRegistry.cpp — lease 검사 대신 컴파일 시간 class 검사, 이름
// 예약을 건너뛴 타입 등록). name은 class 이름 글(정적 수명)이다.
Result<PlumeTypeId> RegisterEnginePort(const PlumePortClassDesc& desc, StringView name) noexcept;

// 이름 예약을 건너뛴 포트 타입 등록이다(PlumeTypeRegistry.cpp — RegisterEnginePort만 부른다).
Result<PlumeTypeId> RegisterEnginePortType(StringView name) noexcept;

} // namespace rocks::detail
