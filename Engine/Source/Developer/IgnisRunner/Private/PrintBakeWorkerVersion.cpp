#include <IgnisRunner/PrintBakeWorkerVersion.h>

#include "BakeDenoiser.h"

#include <IgnisCore/Backend/BakeMemoryBudget.h>
#include <IgnisCore/Worker/BakeWorkerVersionLine.h>
#include <IgnisCore/Worker/FormatBakeVersion.h>
#include <IgnisCpu/CpuBackendVersion.h>
#include <Base/NumericLimits.h>
#include <stdio.h>

namespace rocks::ignis {

BakeWorkerExit PrintBakeWorkerVersion(const BakeWorkerArguments& arguments,
                                      Allocator& allocator) noexcept {
    BakeSceneSettings settings;
    settings.denoise = arguments.denoise;
    settings.denoiser = arguments.denoiser;
    BakeMemoryBudget budget(NumericLimits<uint64>::Max());
    auto denoiser = MakeBakeDenoiser(settings, budget, allocator);
    if (!denoiser) {
        return denoiser.Error() == ErrorCode::Unsupported ? BakeWorkerExit::Unsupported
                                                          : BakeWorkerExit::Failed;
    }

    auto version = FormatBakeVersion(allocator, arguments.backend, CpuBackendVersion,
                                     denoiser.Value()->Identity());
    if (!version) {
        return BakeWorkerExit::Failed;
    }

    const StringView text = version.Value().View();
    const bool isWritten =
        printf("%.*s%.*s\n", static_cast<int>(BakeWorkerVersionPrefix.ByteCount()),
               BakeWorkerVersionPrefix.Data(), static_cast<int>(text.ByteCount()),
               text.Data()) > 0 &&
        fflush(stdout) == 0;
    return isWritten ? BakeWorkerExit::Success : BakeWorkerExit::Failed;
}

} // namespace rocks::ignis
