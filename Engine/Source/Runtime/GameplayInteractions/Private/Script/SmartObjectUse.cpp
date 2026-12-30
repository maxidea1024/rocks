#include <GameplayInteractions/Ai/AiTaskUseSmartObject.h>
#include <GameplayInteractions/Script/SmartObjectUse.h>

namespace rocks {

SmartObjectUse::SmartObjectUse(Allocator& allocator) noexcept : finished(allocator) {
}

SmartObjectUse::~SmartObjectUse() noexcept = default;

void SmartObjectUse::Abort() const noexcept {
    // 끝내는 동안 이 객체를 다시 부를 수 있으므로 task를 붙잡는다.
    if (const SharedPtr<AiTaskUseSmartObject> task = task_) {
        task->RequestAbort();
    }
}

} // namespace rocks
