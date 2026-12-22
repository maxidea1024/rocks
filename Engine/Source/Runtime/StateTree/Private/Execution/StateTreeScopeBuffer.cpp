#include <Platform/Fatal.h>
#include <StateTree/Execution/StateTreeScopeBuffer.h>

namespace rocks {

namespace {

// 평가 범위 버퍼 할당 tag다('STES').
constexpr uint32 StateTreeEvaluationScopeTag = 0x53544553u;

} // namespace

StateTreeScopeBuffer::~StateTreeScopeBuffer() noexcept {
    Free();
}

Result<void> StateTreeScopeBuffer::TryReserve(usize size, usize alignment) noexcept {
    if (size == 0 || (size <= size_ && alignment <= alignment_)) {
        return Result<void>::Success();
    }

    const usize newSize = size > size_ ? size : size_;
    const usize newAlignment = alignment > alignment_ ? alignment : alignment_;
    auto memory = allocator_.Allocate(newSize, newAlignment, StateTreeEvaluationScopeTag);
    if (!memory) {
        return Result<void>::Failure(memory.Error());
    }

    Free();
    memory_ = memory.Value();
    size_ = newSize;
    alignment_ = newAlignment;
    return Result<void>::Success();
}

void StateTreeScopeBuffer::Free() noexcept {
    if (memory_ != nullptr && !allocator_.Deallocate(memory_)) {
        platform::Fatal("StateTree scope buffer ownership mismatch");
    }

    memory_ = nullptr;
    size_ = 0;
    alignment_ = 0;
}

} // namespace rocks
