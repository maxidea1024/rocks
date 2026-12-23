#pragma once

#include <Core/Memory/Allocator.h>
#include <IgnisCore/Worker/BakeWorkerExit.h>
#include <IgnisRunner/BakeWorkerArguments.h>

namespace rocks::ignis {

// IgnisWorker --print-version의 본체다(Docs/Design/Ignis 14.16.4절). 표준 출력에
// BakeWorkerVersionPrefix와 FormatBakeVersion의 글자를 한 줄 쓴다. 굽지 않는다.
//
// arguments의 denoiser를 이 컴퓨터에서 쓸 수 없으면 아무것도 쓰지 않고 Unsupported다.
ROCKS_IGNISRUNNER_API BakeWorkerExit PrintBakeWorkerVersion(const BakeWorkerArguments& arguments,
                                                            Allocator& allocator) noexcept;

} // namespace rocks::ignis
