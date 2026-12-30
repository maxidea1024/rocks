#pragma once

#include <Core/Error.h>
#include <SparksVm/Vm.h>

namespace rocks::detail {

// WorldStreaming의 오류를 스크립트가 받는 `Error`로 바꾼다.
inline sparks::VmScriptError ScriptStreamingErrorOf(ErrorCode error) noexcept {
    switch (error) {
    case ErrorCode::NotFound:
        return sparks::VmScriptError::NotFound;
    case ErrorCode::InvalidArgument:
        return sparks::VmScriptError::InvalidArgument;
    case ErrorCode::Unsupported:
        return sparks::VmScriptError::Unsupported;
    default:
        return sparks::VmScriptError::Failed;
    }
}

} // namespace rocks::detail
