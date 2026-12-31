#pragma once

#include <Core/Result.h>
#include <Plume/PlumeTypeId.h>

namespace rocks {

// MousePositionPort를 Plume 엔진 모듈 포트로 등록한다(Docs/Design/Plume/09-DataPorts/
// 09.23-Pu8hExternalPortAndIssues.ko.md 9.23.4절 "등록" — EnginePlume 포트와 같은 길,
// RegisterPlumeEngineModulePort). 플러그인 모듈 시작(Startup)이 부른다. 멱등이다(같은 서술이면 기존
// 타입). 등록은 풀지 않는다(프로세스 끝까지 — 서술·함수 테이블은 모듈 정적 저장소).
//
// 사용 예:
//   auto type = RegisterPlumeMousePositionPort();
//   if (!type) { return Result<void>::Failure(type.Error()); }
//
// 오류: 등록 오류(다른 서술로 같은 이름 AlreadyExists, 포트 class 상한 CapacityExceeded, 할당
// OutOfMemory). 실패는 굳지 않는다(다음 호출이 다시 한다).
// 스레드: 어느 스레드에서도 된다.
ROCKS_PLUMEMOUSEPOSITIONSAMPLE_API Result<PlumeTypeId> RegisterPlumeMousePositionPort() noexcept;

} // namespace rocks
