#pragma once

#include <Core/Result.h>
#include <Ignis/BakeWorkerRunDesc.h>
#include <Ignis/BakeWorkerRunResult.h>

namespace rocks {

// 굽기 worker(IgnisWorker)를 돌리고 끝날 때까지 기다린다(Docs/Design/Ignis 14.10.12절). 진행은
// desc.parent의 하위 작업으로 보이고, desc.cancel로 취소한다. worker는 낮은 우선순위로 돈다.
//
// 종료 코드가 0이고, result.rigr의 장면 revision이 맞고, checksum이 단위 파일의 해시와 맞을 때만
// status가 Ok다. 그 밖의 실패는 진단(IGN017·IGN018)에 남긴다.
//
// 예:
//   BakeWorkerRunResult result;
//   if (auto run = RunBakeWorker(desc, result); !run) { return run; }
//   if (result.status == BakeWorkerRunStatus::Ok) { /* 후처리와 게시 */ }
//
// 실패: InvalidArgument(경로가 비어 있음), OutOfMemory. worker의 실패는 오류가 아니라 status다.
// 스레드: 부른 스레드가 끝날 때까지 막힌다. 게임 스레드에서 부르지 않는다.
ROCKS_IGNIS_API Result<void> RunBakeWorker(const BakeWorkerRunDesc& desc,
                                           BakeWorkerRunResult& out) noexcept;

} // namespace rocks
