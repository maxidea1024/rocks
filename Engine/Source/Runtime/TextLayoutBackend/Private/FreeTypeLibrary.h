#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <freetype/freetype.h>
#include <freetype/ftsystem.h>

namespace rocks::text::detail {

// Rocks 할당기를 쓰는 FreeType library 하나다. FreeType은 library마다 독립이므로 서로 다른
// library는 서로 다른 스레드에서 써도 된다. library로 연 face는 이 객체보다 먼저 닫는다.
class FreeTypeLibrary {
public:
    // allocator는 이 객체보다 오래 산다. 만든 뒤 Create를 한 번 부른다.
    explicit FreeTypeLibrary(Allocator& allocator) noexcept;
    ~FreeTypeLibrary();

    FreeTypeLibrary(const FreeTypeLibrary&) = delete;
    FreeTypeLibrary& operator=(const FreeTypeLibrary&) = delete;

    // 오류: OutOfMemory.
    Result<void> Create() noexcept;

    FT_Library Get() const noexcept {
        return library_;
    }

    // 지금까지 실패한 할당 수다. FreeType은 할당 실패를 다른 오류로 알리거나, 그 기능만 뺀 채
    // 성공하기도 한다. 부르기 앞뒤의 수를 견줘 그 호출의 메모리 부족을 안다.
    uint64 FailedAllocations() const noexcept {
        return failedAllocations_;
    }

private:
    static void* Allocate(FT_Memory memory, long size) noexcept;
    static void Free(FT_Memory memory, void* block) noexcept;
    static void* Reallocate(FT_Memory memory, long currentSize, long newSize, void* block) noexcept;

    Allocator& allocator_;
    FT_MemoryRec_ memory_{};
    FT_Library library_ = nullptr;
    uint64 failedAllocations_ = 0;
};

} // namespace rocks::text::detail
