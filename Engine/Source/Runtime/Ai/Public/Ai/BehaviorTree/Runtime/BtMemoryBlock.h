#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>

namespace rocks {

// 정렬을 지킨 node memory byte 블록이다(실행 instance memory와 persistent memory — Docs/Design/
// AiRuntime 4.7절). 이동만 된다. 소멸하면 allocator에 돌려준다.
//
// 사용 예:
//   auto block = BtMemoryBlock::TryMake(allocator, tree.InstanceMemorySize(),
//                                       tree.InstanceMemoryAlignment());
class ROCKS_AI_API BtMemoryBlock {
public:
    BtMemoryBlock() noexcept = default;
    BtMemoryBlock(BtMemoryBlock&& other) noexcept;
    BtMemoryBlock& operator=(BtMemoryBlock&& other) noexcept;
    BtMemoryBlock(const BtMemoryBlock&) = delete;
    BtMemoryBlock& operator=(const BtMemoryBlock&) = delete;
    ~BtMemoryBlock() noexcept;

    // size byte(0으로 채움)를 alignment에 맞춰 만든다. size 0이면 빈 블록이다. 오류: 할당 실패.
    static Result<BtMemoryBlock> TryMake(Allocator& allocator, uint32 size,
                                         usize alignment) noexcept;

    uint8* Data() const noexcept {
        return data_;
    }

    uint32 Size() const noexcept {
        return size_;
    }

    // 같은 크기 블록의 byte를 복사한다(크기가 다르면 계약 위반 — Fatal).
    void CopyFrom(const BtMemoryBlock& source) noexcept;

    // 블록을 돌려준다(빈 블록이 된다).
    void Release() noexcept;

private:
    Allocator* allocator_ = nullptr;
    uint8* data_ = nullptr;
    uint32 size_ = 0;
};

} // namespace rocks
