#include <AnimationRuntime/Composition/AnimationCompositionHandle.h>
#include <Platform/Atomics.h>

namespace rocks {

AnimationCompositionHandle AnimationCompositionHandle::Create() noexcept {
    // 0은 null이다.
    static platform::Atomic<uint64> nextId(1);
    AnimationCompositionHandle handle;
    handle.id = nextId.FetchAdd<platform::MemoryOrder::Relaxed>(1);
    return handle;
}

} // namespace rocks
