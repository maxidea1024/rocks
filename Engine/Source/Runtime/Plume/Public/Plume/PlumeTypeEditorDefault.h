#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Plume/PlumeTypeId.h>

// 타입 편집기 기본값을 매개변수 저장소 값 byte로 쓴다(Docs/Design/Plume/09-DataPorts/
// 09.19-Pu8g2DebugDrawPort.ko.md 9.19.9절 PUD340 — UE FNiagaraEditor*TypeUtilities::
// UpdateVariableWithDefaultValue). 값을 따로 정하지 않은 입력 핀이 갖는 값이다: color는 (1,1,1,1),
// quat는 (0,0,0,1), matrix는 단위 행렬, 나머지 타입은 모든 byte 0이다.
//
// 사용 예:
//   Array<uint8> bytes(allocator);
//   if (auto made = PlumeTypeEditorDefaultBytes(PlumeTypes::Quat, bytes); !made) { ... }
//
// 인자: type은 등록된 타입 번호다. 오류(out은 빈다): 데이터셋 타입이 아니면 InvalidArgument,
// 할당 실패면 OutOfMemory. 스레드: 아무 스레드(타입 등록표 읽기).
namespace rocks {

ROCKS_PLUME_API Result<void> PlumeTypeEditorDefaultBytes(PlumeTypeId type,
                                                         Array<uint8>& out) noexcept;

// type의 타입 편집기 기본값이 모든 byte 0인가다(color·quat·matrix만 아니다). 호출 노드가 저장
// 값을 쓸 입력을 고를 때 쓴다(09.19.9절).
ROCKS_PLUME_API bool PlumeTypeEditorDefaultIsZero(PlumeTypeId type) noexcept;

} // namespace rocks
