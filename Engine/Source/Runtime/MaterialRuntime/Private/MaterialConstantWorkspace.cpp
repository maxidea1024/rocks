#include <MaterialRuntime/MaterialConstantWorkspace.h>

// 상수 평가의 재사용 버퍼다(Docs/Design/MaterialSystem 9.4절 MS4a).
namespace rocks::material {

Result<void> MaterialConstantWorkspace::Prepare(usize instructions) noexcept {
    if (counts_.Size() >= instructions) {
        return Result<void>::Success();
    }

    if (auto resized = components_.TryResize(instructions * ComponentsPerValue); !resized) {
        return resized;
    }

    return counts_.TryResize(instructions);
}

} // namespace rocks::material
