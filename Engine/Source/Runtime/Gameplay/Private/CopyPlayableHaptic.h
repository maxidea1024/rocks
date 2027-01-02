#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <InputActions/Haptics/HapticEffect.h>

namespace rocks::detail {

// 재생할 수 있는 효과의 사본이다. 오류: id가 0이거나 펼치지 않은 커브 에셋 slot이 있으면
// InvalidArgument, 할당 실패.
Result<SharedPtr<input::HapticEffect>> CopyPlayableHaptic(const input::HapticEffect& effect,
                                                          Allocator& allocator) noexcept;

} // namespace rocks::detail
