#pragma once

#include <Core/Result.h>

namespace rocks {

// EnginePlume 모듈의 Plume 포트(CameraPort·DebugDrawPort — 뒤 PU8g 단계가 더한다)와 그 인자 enum
// (PlumeSplitScreenType)을 Plume 엔진 포트로 등록한다(Docs/Design/Plume/09-DataPorts/
// 09.17-Pu8gEngineObjectPorts.ko.md 9.17.2절 — PUD327). 모듈 시작(EnginePlumeModule::Startup)이
// 부른다. 모듈 시작을 거치지 않는 시험·도구는 포트를 찾기 전에 직접 부른다. 멱등이다(같은 서술이면
// 기존 타입). 등록은 풀지 않는다(프로세스 끝까지).
//
// 사용 예:
//   if (auto registered = RegisterEnginePlumePorts(); !registered) { return registered; }
//
// 오류: 등록 오류(RegisterPlumeEngineModulePort·PlumeTypeRegistry::RegisterEnum — 다른 정의로 같은
// 이름 AlreadyExists, 상한 CapacityExceeded, 할당 OutOfMemory). 실패는 굳지 않는다(다음 호출이 다시
// 한다).
// 스레드: 어느 스레드에서도 된다.
ROCKS_ENGINEPLUME_API Result<void> RegisterEnginePlumePorts() noexcept;

} // namespace rocks
