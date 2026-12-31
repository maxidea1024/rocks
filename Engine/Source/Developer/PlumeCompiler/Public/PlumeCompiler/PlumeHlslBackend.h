#pragma once

#include <Core/Result.h>
#include <PlumeCompiler/PlumeGpuKernel.h>
#include <PlumeCompiler/PlumeGpuKernelRequest.h>

// IR 둘(갱신·생성 쪽)을 GPU 시뮬레이션 compute 원문 하나로 옮긴다(Docs/Design/Plume/08-Simulation/
// 08.26-Pu9aHlslBackend.ko.md, 08.25-Pu9GpuPlan.ko.md 8.25.4절). 값은 모두 32 bit uint이고 계산
// 명령마다 PlumeVmOps.rsh의 PlumeOp_<VM 연산 이름>을 한 번 부른다(7.12절 단일 정의 — PUD45·PUD472).
// 산 명령만 IR 순서대로 낸다(죽은 값 제거는 VM 백엔드와 같은 규칙). 같은 요청은 같은 byte다.
//
// 사용 예:
//   PlumeGpuKernelRequest request;
//   request.update = &updateIr;
//   request.spawn = &spawnIr;
//   auto kernel = CompilePlumeIrToHlsl(request);
//
// 오류(Error 로그에 이유, 결과 없음 — 조용한 대체 없음, PUD471):
// - InvalidArgument: IR이 null, 데이터셋 0이 없거나 layout이 맞지 않음(갱신 IR 입력 ≠ 출력, 생성
//   IR 출력 ≠ 갱신 IR 출력), 생성 IR의 데이터셋 0 Input, 데이터셋 0의 noAdvance Input, 갱신 IR의
//   AcquireId, thread uniform 표 오류(slot 밖·같은 slot 둘·갱신 쪽에 ExecutionCount 아닌 값·IR 형이
//   값 종류와 다름).
// - Unsupported: GPU에서 아직 못 하는 명령 — 외부 함수 호출(포트 GPU 함수는 PU9g), 데이터셋 1 이상
//   (이벤트). 시스템 컴파일러가 컴파일 메시지 UnsupportedTarget으로 알린다.
// - OutOfMemory: 할당 실패.
// IR은 바꾸지 않는다. 여러 스레드에서 동시에 불러도 된다.
namespace rocks {

ROCKS_PLUMECOMPILER_API Result<PlumeGpuKernel>
CompilePlumeIrToHlsl(const PlumeGpuKernelRequest& request) noexcept;

} // namespace rocks
