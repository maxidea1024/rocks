#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>

namespace rocks::editor {

// fails를 켠 동안 모든 할당이 실패하는 시험용 allocator다. 해제는 늘 된다.
//
// 사용 예:
//   SwitchedAllocator allocator(bench.env.allocator);
//   allocator.fails = true;    // 이제부터 OutOfMemory
class SwitchedAllocator final : public Allocator {
public:
    explicit SwitchedAllocator(Allocator& inner) noexcept : inner_(inner) {
    }

    Result<void*> Allocate(usize bytes, usize alignment, uint32 tag) noexcept override {
        return fails ? Result<void*>::Failure(ErrorCode::OutOfMemory)
                     : inner_.Allocate(bytes, alignment, tag);
    }

    Result<void> Deallocate(void* address) noexcept override {
        return inner_.Deallocate(address);
    }

    bool fails = false;

private:
    Allocator& inner_;
};

} // namespace rocks::editor
