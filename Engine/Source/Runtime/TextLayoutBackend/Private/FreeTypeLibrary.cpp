#include "FreeTypeLibrary.h"

#include <freetype/ftmodapi.h>
#include <stddef.h>
#include <string.h>

namespace rocks::text::detail {

namespace {

// FreeType 블록 정렬(malloc과 같은 보장)이다.
constexpr usize FreeTypeBlockAlignment = alignof(max_align_t);

} // namespace

FreeTypeLibrary::FreeTypeLibrary(Allocator& allocator) noexcept : allocator_(allocator) {
    memory_.user = this;
    memory_.alloc = Allocate;
    memory_.free = Free;
    memory_.realloc = Reallocate;
}

FreeTypeLibrary::~FreeTypeLibrary() {
    if (library_ != nullptr) {
        FT_Done_Library(library_);
    }
}

Result<void> FreeTypeLibrary::Create() noexcept {
    if (FT_New_Library(&memory_, &library_) != FT_Err_Ok) {
        library_ = nullptr;
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    FT_Add_Default_Modules(library_);
    FT_Set_Default_Properties(library_);
    // 모듈 추가는 실패를 알리지 않는다. 그대로 쓰면 그 모듈의 글꼴이 모르는 형식이 된다.
    return failedAllocations_ != 0 ? Result<void>::Failure(ErrorCode::OutOfMemory)
                                   : Result<void>::Success();
}

void* FreeTypeLibrary::Allocate(FT_Memory memory, long size) noexcept {
    auto* self = static_cast<FreeTypeLibrary*>(memory->user);
    auto block = self->allocator_.Allocate(static_cast<usize>(size), FreeTypeBlockAlignment);
    if (!block) {
        ++self->failedAllocations_;
        return nullptr;
    }

    return block.Value();
}

void FreeTypeLibrary::Free(FT_Memory memory, void* block) noexcept {
    if (block != nullptr) {
        (void)static_cast<FreeTypeLibrary*>(memory->user)->allocator_.Deallocate(block);
    }
}

// FreeType이 이전 크기를 주므로 새 블록에 옮기고 이전 블록을 놓는다.
void* FreeTypeLibrary::Reallocate(FT_Memory memory, long currentSize, long newSize,
                                  void* block) noexcept {
    void* resized = Allocate(memory, newSize);
    if (resized != nullptr && block != nullptr) {
        memcpy(resized, block, static_cast<size_t>(currentSize < newSize ? currentSize : newSize));
        Free(memory, block);
    }

    return resized;
}

} // namespace rocks::text::detail
