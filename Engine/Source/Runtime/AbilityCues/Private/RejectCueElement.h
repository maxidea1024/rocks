#pragma once

#include <AbilityCues/CueDataReader.h>
#include <AbilityCues/CueRuntimeElement.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>

namespace rocks::detail {

// problem을 알리고 실행 객체 없이 끝낸다. 오류: 할당 실패.
inline Result<UniquePtr<CueRuntimeElement>> RejectCueElement(const CueDataReader& reader,
                                                             const char* problem) noexcept {
    using Made = Result<UniquePtr<CueRuntimeElement>>;
    auto rejected = reader.Reject(problem);
    return rejected ? Made::Success({}) : Made::Failure(rejected.Error());
}

} // namespace rocks::detail
