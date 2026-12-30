#include "../IgnisAllocator.h"
#include "BakeWorkerProcess.h"

#include <Ignis/RunBakeWorker.h>

namespace rocks {

Result<void> RunBakeWorker(const BakeWorkerRunDesc& desc, BakeWorkerRunResult& out) noexcept {
    if (desc.scenePath.IsEmpty() || desc.outDirectory.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    out = BakeWorkerRunResult();
    BakeWorkerProcess process(desc, out, detail::IgnisAllocator());
    const ErrorCode error = process.Run();
    return error == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(error);
}

} // namespace rocks
