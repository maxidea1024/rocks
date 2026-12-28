#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Plume/PlumePortArgument.h>
#include <Plume/PlumeTypeId.h>

// 포트 함수 입력 기본값을 매개변수 저장소 값 byte로 쓴다(Docs/Design/Plume/09-DataPorts/
// 09.7-Pu8aPortFoundation.ko.md 9.7.2절 성분 규칙 — defaultFloats의 float 성분 다음 half 성분,
// 그다음 defaultInts의 int32 성분, layout 밖 byte는 0). 기본값 성분이 없으면 타입 편집기
// 기본값(PlumeTypeEditorDefaultBytes — 09.19.9절 PUD340)이다. 호출 노드의 입력
// 기본값(PlumeSchema)과 컴파일러의 연결 없는 입력(09.8.5절 11)이 같은 byte를 쓴다.
//
// 사용 예:
//   Array<uint8> bytes(allocator);
//   if (auto made = PlumePortArgumentDefaultBytes(argument, type, bytes); !made) { ... }
//
// 인자: type은 argument.type의 등록 번호다. 오류(out은 빈다): type이 데이터셋 타입이 아니면
// InvalidArgument, 기본값 성분 수가 layout과 다르면 InvalidArgument(등록 검사를 지난 서술은 늘
// 맞다), 할당 실패면 OutOfMemory. 스레드: 아무 스레드(타입 등록표 읽기).
namespace rocks {

ROCKS_PLUME_API Result<void> PlumePortArgumentDefaultBytes(const PlumePortArgument& argument,
                                                           PlumeTypeId type,
                                                           Array<uint8>& out) noexcept;

} // namespace rocks
