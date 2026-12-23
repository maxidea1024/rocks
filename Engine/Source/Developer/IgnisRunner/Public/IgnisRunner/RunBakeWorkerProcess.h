#pragma once

#include <Core/Memory/Allocator.h>
#include <IgnisCore/Worker/BakeWorkerExit.h>
#include <IgnisRunner/BakeWorkerArguments.h>

namespace rocks::ignis {

// IgnisWorker 프로그램의 본체다: 진행 보고와 부모 제어를 켜고 RunBake를 부른다. 표준 출력은 진행
// 줄(JSONL)만 쓴다.
ROCKS_IGNISRUNNER_API BakeWorkerExit RunBakeWorkerProcess(const BakeWorkerArguments& arguments,
                                                          Allocator& allocator) noexcept;

} // namespace rocks::ignis
