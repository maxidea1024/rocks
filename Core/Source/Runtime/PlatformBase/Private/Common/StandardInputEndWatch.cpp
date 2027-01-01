#include <Platform/StandardStream.h>

namespace rocks::platform {

bool StandardInputEndWatch::HasEnded(uint64 nowNs) noexcept {
    if (hasEnded_ || nowNs - checkedNs_ < CheckIntervalNs) {
        return hasEnded_;
    }

    checkedNs_ = nowNs;
    const FileTransfer read = ReadStandardInput(buffer_, sizeof(buffer_), 0);
    hasEnded_ = !read.status && read.status.code != FileCode::NoProgress;
    return hasEnded_;
}

} // namespace rocks::platform
